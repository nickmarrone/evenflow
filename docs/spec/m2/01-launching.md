# Launching and Next Actions

This adds to [Transport and the Grid](../m1/02-transport-and-grid.md), whose rules stay as they are except where this file says so.

## Launch modes

- **GRID-30** Each clip has a *launch mode*: *Trigger* (default), *Gate*, *Toggle* or *Repeat*. The mode says what pressing and releasing the Slot's own launch control does. *Pressing* is a mouse button or a key going down, and *releasing* is the same one coming up.
- **GRID-31** *Trigger*: pressing launches the clip, releasing does nothing ([GRID-4](../m1/02-transport-and-grid.md)).
- **GRID-32** *Gate*: pressing launches the clip, and it plays while the control is held. Releasing stops it on the next boundary of its launch quantization. A release before the clip has started cancels the launch *(proposed)*. A later launch or stop from elsewhere takes over from a control that is held, and its release then does nothing; the same goes for Repeat *(proposed)*.
- **GRID-33** *Toggle*: pressing launches a clip that is not playing, and stops one that is, on the next boundary of its launch quantization. Pressing while either is still pending cancels it *(proposed)*.
- **GRID-34** *Repeat*: pressing launches the clip, and while the control is held the clip starts again from its start on every boundary of its launch quantization. After the release it plays on from where it is. With a quantization of None, Repeat acts as Trigger *(proposed)*.
- **GRID-35** A launch that does not come from the Slot's own control (from a Scene, a Group's Slot or a Next Action) is always a Trigger, whatever the clip's mode; so is `Launch` from a menu *(proposed)*. The Return key on a selected clip is the Slot's own control: it can be held.

## Legato

- **GRID-36** Each clip has a *Legato* switch, off by default. When a clip with Legato on replaces another on its track, it starts as far into itself as it would be had it been launched when the clip before it was. Loops of the same length therefore stay in step, and a chain of Legato launches keeps the first clip's start *(proposed)*.
- **GRID-37** Legato does not change when a launch happens: the clip's launch quantization still applies. If the track was not playing a clip, a Legato clip starts from its start, and so does one launched again while it plays itself *(proposed)*. A note that would have begun before the moment it takes over is not heard. If the time reached lies after the end of a clip that does not loop, the clip ends at once and the track is silent *(proposed)*.

## Stopping, cancelling and selecting

- **GRID-40** An empty Slot has a *stop mark*, on by default. While it is on, launching the Slot's Scene stops the track ([GRID-10](../m1/02-transport-and-grid.md)); when the user removes it, the track plays on. Clicking the mark of an empty Slot stops the track's clip as the track's stop control does. A Slot keeps its mark's setting while a clip is in it, and a Group's Slots have none of their own: those of its tracks count *(proposed)*.
- **GRID-41** *Cancel pending launches* drops every launch and stop that has not happened yet, on all tracks; what is playing plays on. A single track's pending launch can be cancelled from its Slot, and a pending Scene from its launch control, with *Cancel launch* in their menus *(proposed)*.
- **GRID-42** *Stop all clips* stops every track's clip on the next boundary of the global quantization. The transport runs on ([TR-1](../m1/02-transport-and-grid.md)). *From milestone 3 on, it also takes the tracks off the Timeline ([GRID-65](../m3/02-grid-and-timeline.md)).*
- **TR-14** *Stop all sound*, a button beside Stop and Ctrl+Shift+Space (Cmd on macOS), silences everything at once, without asking. The transport stops where it is, and with it the MIDI clock and the CV clock; clips and notes end, and launches that wait are dropped. What sounds fades out in at most 20 ms, and then all effects and plugins are emptied, on tracks, Groups, Returns and Main. Gates go to 0 V and pitch outputs hold their value, as in [CV-7](../m1/07-cv-and-sync.md). Every MIDI output gets All Notes Off and All Sound Off on each channel. Every *Freeze* that is on is switched off, which is one undo step; no other setting changes *(proposed)*.
- **GRID-43** A general setting, *Select the next Scene on launch*, off by default, moves the selection to the Scene below whenever the selected Scene is launched, so one key can step through the Scenes *(proposed)*.
- **GRID-44** *Capture playing clips* adds a Scene below the selected one that holds a copy of every clip now playing, in its own track's column. Where a track plays nothing, the new Slot is empty with its stop mark on. What is playing is not touched. The command is one undo step.

## Scene tempo and time signature

- **GRID-45** A Scene may have a tempo, a time signature, or both ([TR-4](../m1/02-transport-and-grid.md), [TR-5](../m1/02-transport-and-grid.md)). Each takes effect at the moment the Scene's clips start. A Scene without one leaves it as it is. If the Scene's launch is cancelled, or another Scene's takes its place, before then, nothing changes; neither does launching only a Group's Slot in the Scene ([GRP-6](02-routing.md)) *(proposed)*.
- **GRID-46** A tempo or time signature set by a Scene becomes the Project's, as though the user had typed it, but it is not an undo step, since launches are not undoable ([PRJ-30](../m1/08-project.md)). Undoing an edit of something else leaves it as the Scene set it *(proposed)*. *From milestone 3 on, where the Timeline has changes of tempo or time signature, the Scene's are held and the Project's stay ([TMP-11](../m3/06-tempo.md)).*
- **GRID-47** While Evenflow follows an incoming MIDI clock, a Scene's tempo is ignored and shown as such ([SYNC-10](../m1/07-cv-and-sync.md)).
- **TR-13** A time signature that changes while the transport runs starts a new bar at that moment. Bars, and with them launch boundaries, the metronome's downbeats and synced Modulators counted in bars, are counted from the last change; until there is one they are counted from tick 0, as in [TR-12](../m1/02-transport-and-grid.md). A launch that waits then does so for a boundary of the new bars. Returning the position to the start forgets the changes, and the signature stays what it last was *(proposed)*. *From milestone 3 on, bars of the Timeline are counted from its own changes ([TMP-8](../m3/06-tempo.md)).*

## Moving inside a playing clip

- **GRID-50** *Nudge back* and *Nudge forward* move the playing clip of the selected track against the transport by one step of the global quantization, or by 1/16 note where that is None *(proposed)*. The move happens at once and is declicked ([AUD-44](../m1/03-audio-clips.md)); notes cut off by it get their note-off ([MID-11](../m1/04-midi-clips.md)). Moved back past its beginning, a clip with a loop is where the loop would have been, and one without starts again. A nudge of a Group moves the clips of its tracks *(proposed)*.
- **GRID-51** *Play from here*: in the clip's own view, a modified click on the time ruler makes the playing clip jump to that point on the next boundary of the global quantization. If the clip is not playing, it is launched from there. An audio clip's waveform is its ruler. A place before what plays counts as the start marker, or with a loop as in GRID-50 *(proposed)*.
- **GRID-52** Launching the clip again, or its Scene, undoes any nudge. Nudges are not edits and not saved *(proposed)*.

## Next Actions

A Next Action says what a track does after a clip has played for a while, without anyone touching the Grid.

- **NEXT-1** Each clip, and each Scene, has a Next Action that is on or off; off by default. It is made of two *choices*, A and B, a *chance* and a *time*. A is *Next* and B *Play on* until the user says otherwise *(proposed)*.
- **NEXT-2** The chance is one number from 0 to 100 %: how often A is taken. Otherwise B is. The default is 100 %, so that B counts only once the user wants it *(proposed)*.
- **NEXT-3** Each choice is one of:
  - *Play on*: nothing changes, and the time starts again.
  - *Stop*: the track stops.
  - *Again*: the clip starts again from its start.
  - *Previous*, *Next*: the clip above or below in the run. Above the first is the last, and below the last is the first *(proposed)*.
  - *First*, *Last*: the first or last clip of the run.
  - *Any*: a clip of the run at random, this one included.
  - *Other*: a clip of the run at random, this one left out.
  - *Jump*: the clip in the Scene the user names. If that Slot is empty, the track stops if the Slot has a stop mark (GRID-40), and otherwise plays on *(proposed)*.
- **NEXT-4** A *run* is the unbroken group of filled Slots on one track that the clip is in: an empty Slot above or below ends it. In a run of one clip, *Previous*, *Next*, *First*, *Last*, *Any* and *Other* all mean *Again* *(proposed)*. Clips that are not active ([AUD-46](../m1/03-audio-clips.md)) stay part of the run but are passed over *(proposed)*.
- **NEXT-5** The time is either *linked* (default) or *fixed*.
  - Linked: the action is due when the clip has played through a chosen number of times, 1 by default. A looped clip has played through once when it first reaches the end of its loop, and again at each further pass. A clip without a loop has played through when it ends, whatever the number chosen *(proposed)*.
  - Fixed: the action is due a chosen length of bars, beats and sixteenths after the launch; default one bar.
- **NEXT-6** A Next Action happens exactly when it is due, on the sample, and does not wait for a launch boundary *(proposed)*. The clip it launches follows on without a gap.
- **NEXT-7** What plays next is known ahead of time: choices that use chance are drawn when the clip starts, and the clip about to be launched is shown as pending for the last bar before it starts *(proposed)*. If the user changes the Next Action meanwhile, it is drawn again.
- **NEXT-8** Launching a clip or a stop on the track by hand drops the Next Action of the clip it replaces, as soon as the new one starts. While a launch by hand is pending, a Next Action that comes due earlier still happens, and the pending launch stays pending.
- **NEXT-9** A Project-wide switch in the transport bar turns all Next Actions off and on. While it is off, clips play as if they had none. It is on by default and saved with the Project.

## Next Actions of Scenes

- **NEXT-10** A Scene's Next Action has the same choices, where the clips of a run are replaced by the Scenes of the Grid that hold at least one clip, up to an empty Scene above and below. *Stop* stops every track; *Jump* names a Scene.
- **NEXT-11** Its time is fixed (default four bars), or linked: due when the Scene's longest clip has played through the chosen number of times *(proposed)*.
- **NEXT-12** While a Scene with a Next Action plays, its clips' own Next Actions work as usual. When both are due at the same moment, the Scene's happens and the clips' are dropped.
- **NEXT-13** A Scene's Next Action is dropped when another Scene is launched, when all clips are stopped, or when the transport stops. Launching single clips does not drop it.
- **NEXT-14** When the same Project is played from the start twice in the same way, its random choices come out the same, as a random LFO's values do ([LFO-2](../m1/09-modulation.md)) *(proposed)*.

## Decided in review

1. **How chances are expressed** (NEXT-2). One percentage, or a weight for each choice. *Decided:* one percentage; two weights can say the same thing in many ways, and *Play on* covers "sometimes do nothing".
2. **Quantizing Next Actions** (NEXT-6). *Decided:* never quantize them. A linked action falls on the clip's own end, and a fixed one is already in bars and beats; waiting for a boundary would leave a gap in clips with odd lengths, which are the reason to use them.
3. **Gate and Scenes** (GRID-35). A Scene's launch control could be held too, with its Gate clips stopping on release. *Decided:* not in this milestone; it makes the effect of a Scene depend on how long a mouse button is held.
4. **A Scene's tempo as a change to the Project** (GRID-46). It could instead last only until the transport stops. *Decided:* as written: what the transport bar shows is always the Project's tempo, with no second, hidden one.
5. **Launch velocity scaling the clip's volume** is in the outline for this milestone. *Decided:* move it to milestone 5: until then nothing launches a clip with a velocity, since MIDI mapping comes there.
