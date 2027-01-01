# Project and performance

## Project

- **PRJ-54** Kept where:

  | What | In the Project | Undo step |
  |---|---|---|
  | Mappings of the Project, crossfader and its sides | yes | yes |
  | Mappings for every Project, cue output, *Remote* switches | on the computer | no |
  | Notes' chance, repeats, curves; scale, groove and tuning in use | yes | yes |
  | Grooves, tags and favourites of the browser | in the user's folder | no |
  | Places | yes | yes |
  | Frozen sound | yes, as files | freezing is |
  | Tempo sync and *Cue* switches | no | no |

- **PRJ-55** *Save As*, *Collect*, missing files and *Remove unused files* ([PRJ-51](../m4/08-project-and-performance.md)) cover grooves, tunings and frozen sound. A Project whose controller is missing opens and says what is missing.
- **PRJ-56** Copying a track ([PRJ-47](../m3/08-project-and-performance.md)) brings its groove, its tuning and its MIDI effects.

## Performance

On the development machine, at 48 kHz and 128 frames.

- **PERF-21** 1000 controller mappings with 32 knobs moved at once cost at most 2 % of a core. Each mapping has a knob of its own, so 32 of them move. *(proposed)*
- **PERF-22** Each of the seven effects costs at most 1.5 % of a core for a stereo track at its default settings; the distortion and the saturator at eight times the rate at most 4 % *(proposed)*.
- **PERF-23** 32 MIDI Tracks with three MIDI effects, a groove and 16 voices of MPE each play without dropouts.
- **PERF-24** Freezing the 64 tracks of [PERF-4](../m2/07-project-ui-and-performance.md) takes less time than playing them while nothing plays, causes no dropout while the song does, and brings its CPU load below a third. While a song plays that leaves little of the machine, freezing takes as long as it has to: it is as much work as playing. *(proposed)*
- **PERF-25** The first list of 100 000 files is made in under 2 minutes from a local disk, while a song plays without dropouts; after that the browser opens within 200 ms.
- **PERF-26** A Project that uses nothing of this milestone costs no more than in milestone 4, within 5 %.
