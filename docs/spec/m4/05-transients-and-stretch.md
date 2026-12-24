# Transients, tempo and Slices

Evenflow finds where the hits in a file are and how fast it is. The user can then set Anchors on them, straighten them, and stretch drums without smearing them.

## Transients

- **AUD-51** Evenflow finds the *transients* of each file: the moments where a sound begins sharply. It does so in the background after an import or a recording, keeps them with the other analysis outside the Project ([AUD-3](../m1/03-audio-clips.md)), and never makes a clip wait to be played.
- **AUD-52** On a test set of drum loops with known hits, at least 95 % of the hits that are no more than 30 dB below the loudest are found within 5 ms, and at most 5 % of what is found is none, at the default sensitivity *(proposed)*.
- **AUD-53** Each clip has a *Sensitivity*, 0–100 %, default 50 %, which says how weak a transient may be to count. The user can add a transient, move one and remove one in the waveform. Those changes, and the sensitivity, belong to the clip and are saved and undone with it.

## Tempo

- **AUD-54** On import the source tempo ([AUD-20](../m1/03-audio-clips.md)) is found in this order: metadata in the file; the length, if the file is a clean loop of 1 to 16 bars whose transients fit that number of bars; the tempo that its transients tell; and otherwise the length as before. A clip says which of them it was, and *not sure* where the transients do not agree on one.
- **AUD-55** On music with a steady beat of at least 30 s, the tempo found is within 0.05 BPM of the right one, or of half or double it, for at least 90 % of a test set *(proposed)*. `/2` and `x2` ([AUD-23](../m1/03-audio-clips.md)) put the octave right.
- **AUD-56** The first downbeat is guessed from the transients and is where the clip starts to count; *Set downbeat here* ([AUD-24](../m1/03-audio-clips.md)) corrects it. A long file gets two Anchors, at its first beat and its last, in place of the one of AUD-20.
- **AUD-57** *Follow the beats*, a command on a clip, sets an Anchor on every bar or every beat of a recording whose tempo wanders, as far as the transients tell it, and none where they do not. It is one undo step. With *Take the tempo from this clip* ([TMP-13](../m3/06-tempo.md)) the Timeline then follows a drummer.
- **AUD-58** Clips that exist are never given another tempo by themselves, also not by a newer Evenflow. *Find the tempo again* does it when asked. A recording has the tempo it was recorded at ([REC-14](02-recording.md)) and is not guessed.

## Anchors from transients

- **AUD-59** The place chosen in a waveform, and an Anchor that is slid ([AUD-22](../m1/03-audio-clips.md)), snap to a transient within 8 points of the pointer; Alt ignores it *(proposed)*. *Anchors at transients* sets one on each in the selection, or in the whole clip, without changing the sound.
- **AUD-60** *Quantize* on an audio clip moves its transients towards the grid, by a strength from 0 to 100 %, default 100 %. The grid is a step from 1/4 to 1/32, triplets included. Only transients nearer than half a step move, each to the step nearest to it; what lies between is stretched evenly. It is done with Anchors, so each can be corrected by hand, and is one undo step. The file is not changed.

## Slices

- **AUD-61** *Slices* is a third Stretch mode, for drums and other sounds made of hits. The clip is cut at its transients, and each slice plays at its own speed and pitch from its musical position. So hits stay as sharp as they were at any tempo.
- **AUD-62** *Cut at*: *Transients* (default), or every 1/4, 1/8, 1/16 or 1/32 note. A slice starts on the first sample at or after its position ([TR-6](../m1/02-transport-and-grid.md)), at every buffer size.
- **AUD-63** At a faster tempo a slice is cut off by the next, with a fade of at most 4 ms. At a slower one there is time left after it: *Fill* says whether it is silent (*Off*) or the end of the slice goes back and forth, fading, until the next (*On*, default) *(proposed)*. *Length*, 1–100 %, default 100 %, makes every slice shorter, for a drier loop.
- **AUD-64** At the clip's own tempo, with *Length* at 100 %, the clip plays its file directly, bit for bit ([AUD-32](../m1/03-audio-clips.md)).
- **AUD-65** Transpose and detune work in Slices: each slice plays faster or slower, as a sampler does, from the same position. A ramp of the tempo ([TMP-2](../m3/06-tempo.md)) moves the positions and never bends a pitch. Automation, loops, *Reverse*, Consolidate and playing from the disk work as with the other modes.
- **AUD-66** Changing the mode while the clip plays is declicked. The settings of each mode are kept while another is used.
- **AUD-67** The names of the modes are *Tape* (until now *Repitch*), *Smooth* (until now *High quality*) and *Slices*. This settles what [AUD-30](../m1/03-audio-clips.md) left open. New clips use *Smooth*, as before ([AUD-31](../m1/03-audio-clips.md)) ([Q10](open-points.md#q10)).
