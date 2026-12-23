# Project and performance

## Project

- **PRJ-48** Everything this milestone adds is saved, autosaved, undone and redone as the rest is ([Projects, saving and undo](../m1/08-project.md)), but for these:

  | | Saved | Undo step |
  |---|---|---|
  | Which tracks are armed ([TRK-38](01-inputs-and-monitoring.md)) | no | no |
  | *Punch*, *Count-in*, *Record length*, *Add notes* ([REC-19](02-recording.md) on) | yes | no |
  | Outboards, corrections of the latency, pitch tables ([LAT-9](01-inputs-and-monitoring.md), [LAT-7](01-inputs-and-monitoring.md), [TUN-10](07-tuner.md)) | on the computer | no |
  | Which rows of takes are open, *Listen* on one ([TAKE-8](03-takes.md)) | no | no |
  | What is kept in memory ([REC-38](02-recording.md)) | no | no |
  | Transients and tempo that were found ([AUD-51](05-transients-and-stretch.md)) | in the cache | no |

- **PRJ-49** The document's schema version stays at 1 ([PRJ-46](../m3/08-project-and-performance.md)). A take is written as a clip of the Timeline is, one after the other by row and position, and each point of a controller curve takes one line ([PRJ-3](../m1/08-project.md)).
- **PRJ-50** *Recordings found*: on opening a Project, files of a recording that the document does not name are listed in the list of problems if a crash can have left them there. The user can put them on a new track at the place where they were played, or leave them. A file whose head was not finished is read as far as it goes.
- **PRJ-51** *Remove unused files...* in the File menu lists the files in `media/` that nothing uses, neither the Project nor its undo history, its takes or its recovery copy, with their sizes. What the user ticks goes to the system's trash, or is deleted after asking where there is none. Nothing is ever removed without this command ([Q9](open-points.md#q9)).
- **PRJ-52** *Save As*, *Collect*, missing files, searching and copying tracks ([PRJ-47](../m3/08-project-and-performance.md)) cover takes and recorded files. *Save As* and the first save of a new Project move or link long recordings where the file system can, and otherwise copy them in the background with progress, while everything plays on.
- **PRJ-53** An edit never copies or reads sound: undoing a recording of an hour is as quick as undoing a note.

## Performance

On the development machine of [PERF-1](../m1/01-engine-and-audio-io.md), at 48 kHz and 128 frames, with an SSD. All *(proposed)*.

- **PERF-14** 32 mono inputs are recorded for 10 minutes while the Project of [PERF-4](../m2/07-project-ui-and-performance.md) plays with half its tracks, without a dropout and with not a sample missing.
- **PERF-15** 64 Audio Tracks play stretched clips of 10 minutes each from the disk without dropouts and without *Disk too slow*, also in a loop of four bars and with a locate every five seconds ([PERF-9](../m3/08-project-and-performance.md)).
- **PERF-16** A Project of 40 stereo tracks of 10 minutes takes less than 1 GB of memory for its sound, where it took 9 GB, and opens within the time of [PERF-13](../m3/08-project-and-performance.md).
- **PERF-17** Finding the transients and the tempo of a stereo file of 10 minutes takes less than 10 s on one core, and never costs a dropout.
- **PERF-18** 64 tracks with clips in Slices cost less than 64 in Smooth do.
- **PERF-19** With nothing armed, no input and no file from the disk, a Project costs no more than in milestone 3, within 5 %.
