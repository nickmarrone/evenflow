# The Timeline

Clips placed in time, and how the transport moves through them. How a track changes between its Grid clips and its Timeline is in [Grid and Timeline](02-grid-and-timeline.md), editing in [Editing](03-editing.md).

## Clips on the Timeline

- **TLN-1** The Timeline and the Grid have the same tracks, with the same chains, strips and Sources. Audio Tracks and MIDI Tracks have clips on the Timeline, each at a position in ticks from tick 0. Groups, Returns and Main have none there, only [automation](04-automation.md). The clips of the Timeline and those in Slots are apart: an edit of one never changes the other.
- **TLN-2** A clip on the Timeline has a position, a length, and the properties of a clip in a Slot ([AUD-10](../m1/03-audio-clips.md) to [AUD-48](../m1/03-audio-clips.md), [MID-10](../m1/04-midi-clips.md)). It starts at its position, so its launch quantization, launch mode, Legato and Next Action do nothing. A clip copied from a Slot keeps them for when it is copied back *(proposed)*.
- **TLN-3** A stretched clip and a MIDI clip have their length in ticks, so they start and end at the same places at any tempo. A clip that is not stretched has its length in samples of its file ([AUD-11](../m1/03-audio-clips.md)): it starts at its tick, plays at its own speed, and at another tempo ends at another tick.
- **TLN-4** A clip with a loop fills its length with passes of the loop, and may start and end anywhere in one. A clip without a loop is never longer than the part of it that plays.
- **TLN-5** Two clips on one track do not overlap, except in a crossfade ([TED-13](03-editing.md)). Where a clip that is not stretched would run into the next because the tempo is higher, it ends where the next starts. Its own length stays as it was for when there is room again.
- **TLN-6** A clip starts on the first sample at or after its tick ([TR-6](../m1/02-transport-and-grid.md)), a stretched one too ([AUD-34](../m1/03-audio-clips.md)), at every buffer size. Clips at the same tick start on the same sample.
  - *Detail (proposed).* What is coming is known, so a clip in High quality is made ready in the half second before it starts, as one that waits for its launch is ([PERF-1](../m1/01-engine-and-audio-io.md)).
- **TLN-7** A clip ends on the first sample at or after the tick of its end. Notes still sounding get their note-off there ([MID-11](../m1/04-midi-clips.md)), and audio is declicked ([AUD-44](../m1/03-audio-clips.md)).
- **TLN-8** Where two clips touch and the second goes on exactly where the first leaves off, with the same file or notes and the same settings, they play as one: no declick, no new start of the stretcher, and a note across the join sounds on. The sound is the same, bit for bit, as that of one clip.
- **TLN-9** A clip that is not active ([AUD-46](../m1/03-audio-clips.md)) or whose file is missing ([AUD-50](../m1/03-audio-clips.md)) is silent and keeps its place. Linking a missing file links it in Slots and on the Timeline together.
- **TLN-10** The start of a clip on the Timeline is a start for a Modulator that *Launches* trigger ([MOD-21](../m2/04-modulators.md)), and its end lets go of it. A join as in TLN-8 is neither, nor is a loop pass inside a clip.
- **TLN-11** Audio of Timeline clips is held in memory, as that of the Grid is ([GRID-20](../m1/02-transport-and-grid.md)). Clips of one file share it ([Q12](open-points.md#q12)). *From milestone 4: long files play from the disk ([DSK-1](../m4/04-from-the-disk.md)).*
- **TLN-12** A Project has no end of its own. Past the last clip the transport runs on in silence ([TR-1](../m1/02-transport-and-grid.md)). *End of the Timeline* means the end of its last clip.

## Moving the position

- **TR-15** *Locate* sets the position to any tick from 0 on. While the transport is stopped it does so at once. While it plays, the old place sounds on until what is heard at the new one is ready, at most half a second *(proposed)*. Then the transport goes over on one sample, with the new tick on that sample, and the old sound fades out in a few milliseconds.
  - *Detail (proposed).* A clip in High quality must hear a tenth of a second of its audio before it can sound. Doing that for many tracks in one block would cost a dropout. So the engine spreads it over the blocks before the jump, and the more stretched clips there are, the longer it takes. After a locate while stopped, what is there is made ready before Play is pressed.
- **TR-16** Playing from the middle of the Timeline, after a locate, a return of the loop or a start there, sounds as the Timeline is at that place:
  - an audio clip plays from the place it would be at;
  - a note that started earlier in the part of the clip that plays, and is not over yet, starts at once at its own velocity, unlike in a clip that Legato takes over ([GRID-37](../m2/01-launching.md)) *(proposed)*;
  - automation has the value of that place from the first sample;
  - what is synced to the transport is where the position says ([LFO-7](../m1/09-modulation.md), [RND-6](../m2/04-modulators.md)); free Modulators go on;
  - the Devices are not emptied: an echo of the old place rings out.
- **TR-17** A locate while playing leaves the clips of the Grid playing on where they are. A launch that waits does so for a boundary of the new place, as after a Song Position ([SYNC-12](../m1/07-cv-and-sync.md)).
- **TR-18** The Timeline has one *loop range*, a start and an end in ticks at least a 1/16 note apart *(proposed)*, and a switch, off by default. Both are saved with the Project. A change of the range is an undo step; the switch is not *(proposed)*.
- **TR-19** While the switch is on and the transport comes to the end of the range from before it, it goes on at the start: the sample on which the end's tick would sound plays the start's tick. There is no gap, and the part of a tick that is left over is carried along, so that a thousand passes last as long as a thousand times the range, within one sample. Started after the end of the range, the transport plays on without looping.
- **TR-20** The loop does not touch the clips of the Grid: they, and their Next Actions, go on in their own time. Launch boundaries are counted at the position the transport has.
- **TR-21** Stop halts playback. Stop while stopped goes back to the place that was last located to or started from, and Stop there goes to tick 0. In a Project played from the start this is what [TR-2](../m1/02-transport-and-grid.md) says ([Q10](open-points.md#q10)).

## Sync and plugins

- **SYNC-14** For MIDI clock out and for the CV clock, a locate while playing and each return of the loop are jumps: a port with Sync gets Stop, Song Position and Continue or Start ([SYNC-1](../m1/07-cv-and-sync.md)), and the reset output sends a pulse ([CV-32](../m1/07-cv-and-sync.md)). No clock is left out or sent twice ([Q11](open-points.md#q11)).
- **SYNC-15** While Evenflow follows an incoming MIDI clock, Song Position locates the Timeline too, and the loop range does nothing and is shown so *(proposed)*: the source says where the music is.
- **PLG-73** Plugins are told, in each block, whether the transport plays, its position in quarter notes and seconds, where the bar starts, the tempo, the time signature and the loop range, in the way of their format. The position is that of the sound they get, so it lines up behind plugins with latency. A change inside a block reaches them on its sample where the format allows, and otherwise with the next part of the block.
  - *Detail (proposed).* Until now a plugin is told only the sample rate, so a synced delay or arpeggiator in a plugin runs at a tempo of its own.
