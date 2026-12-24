# Export

An export renders the Timeline into audio files, faster than real time where it can.

## What is exported

- **EXP-1** The user exports *Main*, *All tracks* or *Chosen tracks*, over the whole Timeline (from tick 0 to its end, [TLN-12](01-timeline.md)), the loop range or the time selection.
- **EXP-2** An export renders what Play from the start of the range gives with all tracks with the Timeline and no control or tempo held. Clips of the Grid are not in it: a performance is recorded first ([REC-1](02-grid-and-timeline.md)). Mute and Solo count as they are set. The metronome, previews, live input, *Listen* and test voltages are never in it.
- **EXP-3** All files of an export have the same length and start on the same sample, which is the first one at the start of the range. Compensated latency is taken off.
- **EXP-4** A track's file holds what the track sends on, after its volume, pan and Mute ([TRK-24](../m2/02-routing.md)), as it arrives at Main. *All tracks* writes a file for each track and Group that is in no Group, and for each Return; a switch adds the tracks inside Groups. With neither effects on Main nor a change of its volume, the files of all that goes to Main, without that switch, add up to Main's file, to within −120 dBFS at 32 bits.
- **EXP-5** Main's file has Main's effects and volume. The tracks' files do not. A track with a hardware output of its own is not in Main's file, but has its own.

## Files

- **EXP-6** Formats: WAV and AIFF with 16 or 24 bits or 32-bit float, and FLAC with 16 or 24 bits; default WAV with 24 *(proposed)*. The sample rate is any of [IO-3](../m1/01-engine-and-audio-io.md), by default the device's. Files are stereo. A WAV file over 4 GB is written so that it can be read (RF64).
- **EXP-7** *Dither*, for 16 and 24 bits, is added once, at the end, as noise with a triangular distribution of ±1 step of the format. On by default for 16 bits, off for 24. With 32-bit float there is none *(proposed)*.
- **EXP-8** Levels above 0 dBFS are kept in 32-bit float. In the other formats they are clipped, and the export says how many samples in which file.
- **EXP-9** *Tail*, on by default: after the end of the range rendering goes on, with nothing new played, until all is below −90 dBFS for a second, at most 30 s; the user can set another limit *(proposed)*. A frozen Device or one with a feedback of 100 % or more reaches the limit, with a fade of the last 10 ms.
- **EXP-10** *As a loop*: the file has exactly the length of the range, and begins with what still sounds from its end. The range is rendered twice in a row and the second pass is kept. Played round and round, it has no gap or click where it starts again.
- **EXP-11** Each file is written under another name beside its place and renamed when it is complete. A file that is there already is replaced only after asking. When the disk is full or the export is cancelled, nothing is left of it.

## How it renders

- **EXP-12** While an export runs, the transport is stopped, nothing is heard, the Project cannot be edited, and progress and *Cancel* are shown. After it, the position, the settings, what each track is with and the values of all plugin parameters are as before. *From milestone 4: an export in real time is heard ([EXP-18](../m4/06-hardware-devices.md)).*
- **EXP-13** Two exports of one Project give the same bytes, dither included, as far as its plugins put out the same twice. Where the sample rate is the device's, they are the samples that playing from there puts out, before dither. *From milestone 4: an export in real time is not the same twice ([EXP-21](../m4/06-hardware-devices.md)).*
  - *Detail (proposed).* A loop of Sends is one block of the device long ([LAT-5](../m2/02-routing.md)), and so are some mappings ([MOD-15](../m1/09-modulation.md)). So an export renders in blocks as long as the device's. Devices and plugins are emptied before it begins.
- **EXP-14** Plugins are told that they do not run in real time, where the format can say so, and are waited for: the limit of [PLG-12](../m1/06-plugins.md) does not apply. One that does not answer for 10 s, or crashes, ends the export, which names it *(proposed)*.
- **EXP-15** What a modular or a MIDI instrument plays cannot be in the file, since no audio comes back into Evenflow before milestone 4. The export window names the tracks that play only hardware. No notes, clocks or voltages are sent during an export: gates and clocks are at 0 V and pitches hold ([Q7](open-points.md#q7)). *From milestone 4: an export can run in real time through hardware ([EXP-17](../m4/06-hardware-devices.md)).*
- **EXP-16** If files or plugins are missing or a plugin has crashed, the window lists them before it starts, and the user can go on or not.
