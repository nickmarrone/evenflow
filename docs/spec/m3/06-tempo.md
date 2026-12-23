# Tempo and time signature over time

A change of tempo or time signature on the Timeline belongs to a place in the song: wherever the transport comes from, that place has the same tempo and the same bar.

## Changes of tempo

- **TMP-1** The Timeline has a list of *tempo changes*, each at a tick, with a tempo from 20 to 999 BPM in steps of 0.01 ([TR-4](../m1/02-transport-and-grid.md)). The first is at tick 0 and is the Project's tempo. From each change the tempo holds until the next, or goes to the next in a *ramp*, evenly over the ticks.
- **TMP-2** A ramp plays in steps of a 1/64 note, counted from its start. Each step has the tempo the ramp has where the step begins, rounded to 0.01 BPM *(proposed)*.
  - *Detail.* So every moment of a ramp has an exact tempo, positions stay whole ticks and exact fractions ([TR-6](../m1/02-transport-and-grid.md)), and live playing, an export and every buffer size agree. A step at 120 BPM is 31 ms long, and in a ramp of 20 BPM over a bar a step is 0.31 BPM, or 5 cents in Repitch.
- **TMP-3** A change takes effect on the first sample at or after its tick, also inside a block. The position after any number of samples is the same at every buffer size.
- **TMP-4** Moving, adding or removing a change moves no clip, note or point: all of them stay at their ticks.
- **TMP-5** A stretched clip follows the tempo. In Repitch it is exactly at its tick. In High quality it is never more than 1 ms away from it during a ramp, and not at all once the tempo has held for a beat, however long the song *(proposed)*.
  - *Detail (proposed).* The heavy steps of stretching are begun ahead, at the tempo of the block before ([ADR 0016](../../adr/0016-stretch-ahead-between-blocks.md)). As the tempo to come is known here, a step that is begun ahead takes that one. It must still be chosen by position alone, so that the sound does not depend on the threads.
- **TMP-6** Synced Modulators, delays ([DLY-1](../m2/06-effects.md)), the metronome, MIDI clock and CV clock follow the changes. The clocks stay on their ticks, 24 and the chosen number to the quarter note.
- **TMP-7** While Evenflow follows an incoming MIDI clock, its tempo counts and the tempo changes rest, as a Scene's tempo does ([GRID-47](../m2/01-launching.md)), and are shown so. Changes of the time signature still count.

## Changes of time signature

- **TMP-8** The Timeline has a list of *time signature changes*, each at a tick. The first is at tick 0 and is the Project's. A change starts a new bar at its tick, and the bar before it may be cut short. The ruler, the metronome, launch boundaries and synced Modulators counted in bars count from the last change at or before the position, so that they do not depend on how the transport got there. For the changes of the Timeline this takes the place of [TR-13](../m2/01-launching.md).
- **TMP-9** A new change snaps to a start of a bar unless Alt is held. Moving or changing one leaves the later ones at their ticks.

## Setting them while playing

- **TMP-10** While there is only the first change of each list, tempo and time signature are those of the Project, as before: typing one, or launching a Scene that has one, sets it ([GRID-46](../m2/01-launching.md)). A time signature set while playing still starts a new bar at that moment, and moving the position back to before that moment forgets it, as going back to the start does (TR-13).
- **TMP-11** Once there are changes of tempo, typing a tempo or launching a Scene with one *takes over* the tempo, as a control that automation drives ([MOD-26](04-automation.md)): it holds, the document is not changed, and the transport bar shows it as held, until *Release* there or *Release all*. The Timeline's tempo then counts again at once. The same goes for the time signature, by itself; until its release, bars are counted from the moment it was set, and once the position is moved to before that, from tick 0 ([Q4](open-points.md#q4)).
- **TMP-12** *Add tempo change here* and *Add time signature here* put one at the position or where the ruler was clicked, with the value heard there.
- **TMP-13** *Take the tempo from this clip*, on a stretched audio clip of the Timeline, writes tempo changes over its length so that it plays at its own speed: one between each two of its Anchors, to the nearest 0.01 BPM, and the tempo of before after its end. Everything else follows. It is one undo step, and refused with a message where a tempo would be outside the range of TMP-1 ([Q8](open-points.md#q8)).
