# Project and performance

## Project

- **PRJ-44** Everything this milestone adds is saved, autosaved, undone and redone as the rest is ([Projects, saving and undo](../m1/08-project.md)), but for these:

  | | Saved | Undo step |
  |---|---|---|
  | The loop range's switch ([TR-18](01-timeline.md)) | yes | no |
  | *Automation follows clips* ([TED-17](03-editing.md)) | on the computer | no |
  | What each track is with ([GRID-71](02-grid-and-timeline.md)) | no | no |
  | What is held ([MOD-26](04-automation.md), [TMP-11](06-tempo.md)) | no | no |
  | View, zoom, open lanes, row heights ([UI-125](09-window.md)) | on the computer | no |
  | The settings of the last export | on the computer | no |

- **PRJ-45** In `project.json`, the clips of a track's Timeline are in order of position, written as those in Slots are. Each point of a lane or a curve and each change of tempo or time signature takes one line ([PRJ-3](../m1/08-project.md)). Moving one clip changes the lines of that clip only, unless its place in the order changes.
- **PRJ-46** The document's schema version goes to 2 with the first part of this milestone that is saved, and stays there until the milestone is done. A document of version 1 is one of version 2 with an empty Timeline, so the migration changes nothing else ([Q6](open-points.md#q6)).
  - *Detail.* Nothing here changes the meaning of what is there already; all of it is new keys. But an older Evenflow passes over keys it does not know, so it would open the Project, play it without its Timeline, and drop that on saving. With version 2 it refuses, with a clear message ([PRJ-2](../m1/08-project.md)).
- **PRJ-47** A Project of milestone 1 or 2 opens with an empty Timeline and sounds as before. Saving over it asks first ([PRJ-2](../m1/08-project.md)).
- **PRJ-48** Copying a track or a Group copies its Timeline clips and its lanes. *Save As*, *Collect*, missing files and searching ([PRJ-11](../m1/08-project.md), [PRJ-12](../m1/08-project.md), [AUD-50](../m1/03-audio-clips.md)) cover Timeline clips as they do Slots.

## Performance

On the development machine of [PERF-1](../m1/01-engine-and-audio-io.md), at 48 kHz and 128 frames. All *(proposed)*.

- **PERF-8** 64 Audio Tracks with 2000 stretched clips on the Timeline and four lanes each, half of them moving, play without dropouts, also through ramps of the tempo.
- **PERF-9** A loop of four bars over those 64 tracks goes round for a minute without a dropout, and so does a locate every five seconds.
- **PERF-10** In a Project with 64 tracks, 2000 Timeline clips and 100 000 points, an edit of one clip or point is handed to the engine in under 50 ms and adds less than 100 kB to the undo history. Scrolling and zooming keep to [UI-23](../m1/10-ui.md).
- **PERF-11** The Project of [PERF-4](../m2/07-project-ui-and-performance.md), placed on the Timeline, is exported at least 1.2 times as fast as it plays.
- **PERF-12** With nothing on the Timeline, no automation and no changes of tempo, a Project costs no more than in milestone 2, within 5 %.
- **PERF-13** The Project of PERF-10 opens in under 3 seconds more than its audio files take to read, not counting plugins.
