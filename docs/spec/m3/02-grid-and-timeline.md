# Grid and Timeline

Every track plays either its Timeline or the Grid. This file says when it changes over, and how a performance in the Grid is recorded into the Timeline.

A track that plays its Timeline is *with the Timeline*, else it is *with the Grid*. The command that brings it back is called *Back to Timeline*, since a Return is a kind of track.

## Which one a track plays

- **GRID-60** Each Audio Track and MIDI Track is with the Timeline or with the Grid, never both. All are with the Timeline when a Project opens, and so is a new track. In a Project with nothing on the Timeline this changes nothing that is heard.
- **GRID-61** Launching a clip in the Grid, whether from its Slot, a Scene, a Group's Slot or a Next Action, takes its track to the Grid at the moment the clip starts. Until then the Timeline plays on and the launch waits as any does ([GRID-5](../m1/02-transport-and-grid.md)). The Timeline's clip gives way as a replaced clip does ([GRID-2](../m1/02-transport-and-grid.md)): on the boundary's sample, declicked, its notes ended.
- **GRID-62** A track stays with the Grid until it is told to go back: also when its clip has ended or was stopped, and when the transport stops and starts again. It is then silent rather than back with the Timeline.
- **GRID-63** *Back to Timeline* brings one track back, or the tracks of a Group; *All back to Timeline* brings all. It happens on the next boundary of the global launch quantization ([TR-10](../m1/02-transport-and-grid.md)), all tracks on the same sample, and at once while the transport is stopped. Until then it waits like a launch: it is shown, a later launch or stop on the track takes its place, and *Cancel pending launches* drops it ([GRID-41](../m2/01-launching.md)).
- **GRID-64** A track that goes back plays what the Timeline has at that place, as after a locate ([TR-16](01-timeline.md)), or nothing if there is nothing. The Grid's clip gives way as in GRID-61.
- **GRID-65** Stopping a track stops what it plays, whichever that is, and leaves it with the Grid, silent. This holds for the track's stop control, a Group's, the mark of an empty Slot and *Stop all clips* ([GRID-42](../m2/01-launching.md)), each on its boundary as before.
- **GRID-66** Launching a Scene does to a track with the Timeline what it does to one that plays a Grid clip: a filled Slot launches its clip, an empty one with a stop mark stops the track (GRID-65), and an empty one without lets it play on ([GRID-40](../m2/01-launching.md)) ([Q2](open-points.md#q2)).
- **GRID-67** Next Actions belong to clips of the Grid. *Stop*, of a clip or a Scene, leaves its tracks with the Grid as GRID-65 does. A clip's own Next Action never brings a track back to the Timeline *(proposed)*.
- **GRID-68** Neither Stop nor *Stop all sound* ([TR-14](../m2/01-launching.md)) changes what a track is with. Play starts from the position: tracks with the Timeline play it, and those with the Grid wait for a launch. Launching a clip while the transport is stopped starts it ([TR-3](../m1/02-transport-and-grid.md)), and with it the Timeline of the tracks that are with it.
- **GRID-69** A Legato clip ([GRID-36](../m2/01-launching.md)) that replaces a clip of the Timeline starts from its start. Nudging ([GRID-50](../m2/01-launching.md)) does nothing to a track with the Timeline.
- **GRID-70** *Capture playing clips* ([GRID-44](../m2/01-launching.md)) takes the clips of the Grid only. A track with the Timeline gets an empty Slot without a stop mark, so that launching the new Scene leaves it as it was *(proposed)*.
- **GRID-71** What each track is with is not saved and is not an undo step. An edit, undo included, never changes it.

## Recording a performance

*Record* writes what is played in the Grid into the Timeline. Recording from inputs comes in milestone 4 and uses the same button.

- **REC-1** *Record*, left of Play, is a switch. While it is on and the transport runs, the performance is recorded. Switched on while the transport is stopped, it waits for Play or a launch. Switching it off, or Stop, ends the recording. What plays is not changed by either.
- **REC-2** On each track with the Grid, each clip that sounds becomes a clip on the Timeline, from the tick it started to the tick it ended. Passes of a loop are one clip. A nudge, *Play from here*, a restart by *Repeat* and a Legato launch each begin a new one, from the place in the clip that is heard.
- **REC-3** For as long as a track is with the Grid while recording, what the Timeline had there is replaced, by silence where the track is silent, and what its lanes had there by the values that counted, since its lanes rest ([AUT-9](04-automation.md)). A track with the Timeline keeps its clips.
- **REC-4** A control moved by hand while recording is written as [automation](04-automation.md) of its Destination, from the first move until its *Release* or the end of the recording, on tracks of either kind. Moving it takes it over ([MOD-26](04-automation.md)), also where nothing drives it yet. This holds for the panel and the window of a plugin too. A parameter without automation gets a lane, which has its value of before until the first move. Moves less than 50 ms apart are joined by a line; after a longer rest the value steps *(proposed)*. Points are left out as long as the curve stays within 0.5 % of the Destination's travel *(proposed)*. The control's own value stays as it was ([AUT-10](04-automation.md)) ([Q5](open-points.md#q5)).
- **REC-5** Clip Automation that is heard is written as automation of its Destinations ([CLA-5](05-clip-envelopes.md)). A tempo and a time signature that a Scene or the user sets are written as [changes](06-tempo.md) at the tick they took effect.
- **REC-6** A recording is one undo step, made when it ends. The recovery copy ([PRJ-20](../m1/08-project.md)) has what was recorded up to the moment it is written, so a crash loses no more than the autosave interval.
- **REC-7** Played from where the recording started, with all tracks back with the Timeline, the same clips and notes start and end on the same samples as when they were recorded; those launched without quantization, within one sample. Clips that are not stretched or in Repitch give the same samples. Two things differ: a note that a nudge to the same place in a loop cut off rings on, and a note in the middle of which a track went back to its Timeline is not there *(proposed)*.
- **REC-8** While recording, the loop range does nothing *(proposed)*.
- **REC-9** Recording never makes the audio thread wait or allocate. If the performance comes faster than it can be written down, the recording ends, keeps what it has, and says so.
