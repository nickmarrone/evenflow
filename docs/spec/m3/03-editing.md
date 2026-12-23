# Editing in the Timeline

Every edit here is one undo step ([PRJ-30](../m1/08-project.md)) and is heard while the transport plays, without a click ([RT-2](../m1/01-engine-and-audio-io.md)).

## Selecting and snapping

- **TED-1** Either clips are selected, or a *time selection*: a span of time over one or more neighbouring rows, lanes of automation included. Clips are selected by a click, with Shift or Ctrl (Cmd on macOS) several, or by dragging a rectangle from an empty place in the upper part of a row. Dragging in the lower part makes a time selection *(proposed)*.
- **TED-2** Moving, trimming, splitting and selecting snap to a grid whose step the user chooses, from 8 bars to a 1/64 note, triplets included, or that follows the zoom (default). A move keeps the offset a clip had from the grid, and Alt ignores snapping while held, as with notes ([MID-26](../m1/04-midi-clips.md)). What is dragged also snaps to the edges of clips, the position and the loop range *(proposed)*.

## Moving and trimming

- **TED-3** Selected clips move in time and to other tracks of the same kind by dragging, together, keeping their distances. With Ctrl held a copy moves. The left and right arrows move them by a grid step, up and down by a track.
- **TED-4** What is moved, pasted or recorded onto other clips takes their place: a clip that is covered whole is removed, one covered in part is trimmed, and one covered in the middle becomes two. Nothing under it changes until the mouse is let go; Esc cancels.
- **TED-5** Dragging an edge trims the clip. What it plays stays where it is in time. Without a loop an edge stops where the audio or the notes end; with a loop the clip can be made longer either way.
- **TED-6** With a modifier held, dragging inside a clip slides what it plays under its edges *(proposed)*.
- **TED-7** *Split* cuts the selected clips at the position, or all clips in a time selection at both its ends. The sound does not change ([TLN-8](01-timeline.md)): rendered before and after, it is the same bit for bit. A clip's fades stay at its outer edges.
- **TED-8** *Crop* trims the clips in a time selection to it and removes nothing else. On a clip in the Grid, it sets start and end to what is selected in the clip.

## Joining and reversing

- **TED-9** *Consolidate* replaces what each track has in the time selection, or from the first to the last of the selected clips of it, by one clip that sounds the same. On a MIDI Track it holds the notes that are heard. On an Audio Track the clips are rendered with their gain, fades, Stretch and pitch, before the chain, into a new file in `media/`, in 32-bit float at the device's rate. At a tempo that does not change, the track then sounds the same but for the rounding to 32 bits.
  - *Detail (proposed).* The file is rendered in the background, while everything plays on and the old clips stay until it is there. An edit of those clips meanwhile cancels it. The new clip is stretched, with an Anchor at its start and end, at each change of tempo in it and at each beat of a ramp, so that at the tempo it was made at it plays its file directly ([AUD-32](../m1/03-audio-clips.md)). Files that nothing uses any more stay in `media/`, as those of deleted clips do.
- **TED-10** *Reverse* makes an audio clip play backwards what it plays: its start, end, loop, Anchors and fades are mirrored, so that it takes the same time. Doing it again gives the clip as it was, exactly. It works in Slots too, and does not change or copy the file.
  - *Detail (proposed).* The reversed audio is made in memory off the audio thread, and the clip plays on as it was until it is ready. Clips of one file that are reversed share it. MIDI clips are reversed with the other transforms of notes, in milestone 5.

## Fades

- **TED-11** An audio clip on the Timeline has a *fade in* and a *fade out*, from none (default) to the whole clip, together at most as long as it. Each has a curve from −100 % to +100 %, which bends it as [MOD-4](../m1/09-modulation.md) does. They are set by dragging a handle at the clip's upper corners or typed, in ticks for a stretched clip and in time for others.
- **TED-12** A fade works after the clip's gain and before the track's chain, sample by sample. Where a fade is set, it takes the place of the declick at that edge ([AUD-44](../m1/03-audio-clips.md)). MIDI clips have no fades, nor have clips in Slots *(proposed)*.
- **TED-13** Where two audio clips touch, they can have a *crossfade*: a span with the cut in its middle, over which the first fades out while the second fades in. Both play on past the cut for half of it, from their own files. Where one has no more audio, or the next clip would be reached, the crossfade is as short as that needs. Its shape is *Equal power* (default) or *Equal gain* *(proposed)*.
- **TED-14** With *Equal gain*, a crossfade between two halves of one clip that was split gives the sound of the clip, within −90 dBFS, where it is not in High quality. A crossfade goes when its clips no longer touch, and stays when they are moved together.

## Whole pieces

- **TED-15** *Cut*, *Copy*, *Paste*, *Duplicate* and *Delete* work on selected clips and on a time selection. A time selection takes parts of clips along, and the automation of the lanes selected. *Paste* puts it at the position, from the selected track on down; *Duplicate* right after the original. A pasted clip that finds no track of its kind is left out, and the status bar says so.
- **TED-16** *Insert time* puts as much empty time as is selected at the start of the selection, on all tracks at once: clips, automation, tempo and time signature changes, and the loop range after it move later, and clips across it are split. *Remove time* cuts the selected time out of all of it. The Grid is not touched *(proposed)*.
- **TED-17** *Automation follows clips*, a switch, on by default: a clip that is moved, copied or duplicated takes along the automation of its track over its length. On another track, only that of volume, pan, Mute and Sends goes with it, and the rest stays where it was. Deleting a clip leaves the automation *(proposed)*.

## Getting clips onto the Timeline

- **TED-18** Audio and MIDI files dropped on a row make clips there, as an import into a Slot does ([AUD-20](../m1/03-audio-clips.md), [MID-2](../m1/04-midi-clips.md)). Several files, or the tracks of a type-1 MIDI file, go one below the other, on new tracks where there are none of the kind *(proposed)*. A double-click on an empty place of a MIDI Track makes an empty clip of a bar, or of the time selection.
- **TED-19** A clip goes from the Grid to the Timeline and back by copy and paste, or by dragging it over the *Grid | Timeline* switch, which then changes the view. On the Timeline a clip from a Slot is as long as one pass of what it plays. In a Slot a clip from the Timeline plays the same part as it did, and loops if it had a loop.
