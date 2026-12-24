# Transport and the Grid

## Transport

- **TR-1** One transport drives the Project. While it runs, a single musical position advances, whether or not any clip plays. Stopping every clip does not stop the transport.
- **TR-2** Stop halts playback. Stop while already stopped returns the position to the start (tick 0). *From milestone 3 on, it first goes back to where playing started ([TR-21](../m3/01-timeline.md)).*
- **TR-3** Launching a clip or a Scene while the transport is stopped starts the transport *(proposed)*; with MIDI clock following on, the launch waits for the clock to start ([SYNC-12](07-cv-and-sync.md)).
  - *Detail (proposed).* What waits for the clock is shown as waiting, and takes its boundary from where the clock starts. Stop cancels it, as does turning the clock source off; Play starts it without the clock.
- **TR-4** Tempo: 20–999 BPM, default 120, settable to 0.01 BPM. Changing tempo while playing takes effect at once.
- **TR-5** Time signature: numerator 1–99 over 1, 2, 4, 8 or 16; default 4/4. One signature for the whole Project in milestone 1.
- **TR-6** The position is kept as ticks with a sub-tick fraction. An event at tick *t* sounds on the first sample whose position is at or after *t*. Sample positions are never rounded back into the stored document.
- **TR-7** A metronome clicks on beats, accented on the downbeat, while the transport runs; on or off, with its own volume and output channel *(proposed)*.
  - *Detail (proposed).* It goes into Main, or to one audio output of its own, chosen in the audio settings. While that output does not exist or is a CV output, it goes into Main.

## Launch quantization

- **TR-10** The Project has a global launch quantization: None, 8, 4, 2 or 1 bars, or 1/2, 1/4, 1/8, 1/16, 1/32 notes, each also as a triplet. Default 1 bar.
- **TR-11** Each clip has its own launch quantization: Global (default), None, or any value of TR-10.
- **TR-12** Quantization boundaries are counted from tick 0 in bars of the Project's time signature. A launch takes effect on the next boundary after the request, or at once if the request falls exactly on one.

## Tracks and Slots

- **GRID-1** Tracks are columns and Scenes are rows; each cell is a Slot holding at most one clip. Audio clips go only on Audio Tracks and MIDI clips only on MIDI Tracks.
- **GRID-2** A track plays at most one clip at a time. Launching a clip on a track replaces the clip it was playing, at the launch boundary.
- **GRID-3** Every filled Slot has a launch control. Every track has a stop control that stops its clip at the next boundary of the global quantization. *From milestone 3 on, stopping a track also takes it off the Timeline ([GRID-65](../m3/02-grid-and-timeline.md)).*
- **GRID-4** Launch mode in milestone 1 is *trigger*: pressing launches, releasing does nothing. Other launch modes come later.
- **GRID-5** A pending launch is shown until it happens; launching another clip on the same track before then replaces the pending one.
- **GRID-6** The user can add, delete, duplicate, rename, colour and reorder tracks, Scenes and clips, and move or copy clips between compatible Slots.

## Scenes

- **GRID-10** Launching a Scene launches every clip in its row. Each empty Slot in the row stops its track *(milestone 1 has no way to exempt a Slot)*. *From milestone 3 on, stopping a track also takes it off the Timeline ([GRID-65](../m3/02-grid-and-timeline.md)).*
- **GRID-11** Clips launched together by a Scene start on the same sample.
- **GRID-12** Scenes are numbered by position, and the number changes when a Scene moves. A Scene may also have a name.

## Clip audio in memory

- **GRID-20** In milestone 1, all clip audio is loaded into memory when a Project opens or a file is imported, so launching never waits for the disk *(proposed)*. *Milestone 3 keeps to this, for the Timeline too ([TLN-11](../m3/01-timeline.md)).* *From milestone 4: long files play from the disk ([DSK-1](../m4/04-from-the-disk.md)).*
