# The Timeline

The Timeline is where a song gets its shape: clips one after another along bars and beats, instead of beside each other in the Grid. Use it to arrange, to record what you play in the Grid, to draw automation, and to export a song.

**Grid | Timeline** at the top of the window, or Ctrl+T, changes between the two. They show the same tracks, and both are there all the time: the switch changes only what you look at.

## Which one a track plays

Each track plays either its clips on the Timeline or a clip of the Grid, never both.

- When you open a Project, every track is with the Timeline.
- Launch a clip in the Grid, and its track leaves the Timeline at the moment the clip starts. The other tracks play on as they were.
- The track then stays with the Grid, also when the clip ends or you stop it. It is silent then.
- **Back** under the track's name, or Ctrl+B, brings it back to what the Timeline has at that moment. **All back to Timeline** in the status bar, or Ctrl+Shift+B, brings all of them.

Going back waits for the global launch quantization, as a launch does, so it is in time. While the transport is stopped it happens at once.

So you can play a song from the Timeline and take single tracks out of it to improvise.

## Find your way

| To | Do this |
| --- | --- |
| Go to a place | Click the ruler |
| Go to the start, or to the end of the last clip | Home, End |
| Zoom | Ctrl with the wheel, or Ctrl++ and Ctrl+- |
| See the whole song | **Show all** |
| See what is selected | **View > Show Selection** |
| Move sideways | Shift with the wheel |
| Make a row higher | Drag its lower edge |
| Play a part over and over | Drag the loop range in the ruler by its middle or its ends, and switch on **Loop**, or press Ctrl+Shift+L. Ctrl+Alt+L sets the range to the selection |

## Put clips on it

- Drop audio or MIDI files on a row.
- On a MIDI Track, double-click an empty place for an empty clip of a bar.
- Copy a clip in the Grid, press Ctrl+T, and paste it. Or drag it over the **Grid | Timeline** switch, which changes the view while you hold it. The other way works too.
- [Record](#record-a-performance) what you play in the Grid.

A copy is a clip of its own: changing it does not change the one in the Slot.

## Arrange

| To | Do this |
| --- | --- |
| Select clips | Click one, Shift+click or Ctrl+click more, or drag a frame from an empty place in the upper part of a row. Ctrl+A selects all. A right-click on one has a menu of what you can do with them |
| Select time | Drag in the lower part of a row, over as many rows as you like |
| Move | Drag. With Ctrl held, a copy moves. Alt ignores the grid |
| Make longer or shorter | Drag an edge. A clip with a loop goes on for as long as you make it |
| Slide what a clip plays, under its edges | Drag inside it with Shift held |
| Split | Ctrl+K: the selected clips at the position, or all in the time selected at both its ends |
| Cut, copy, paste, duplicate, delete | Ctrl+X, Ctrl+C, Ctrl+V, Ctrl+D, Delete, for clips and for time |
| Keep only the time selected | Ctrl+Shift+X |
| Put empty time in, or take time out, on all tracks | Ctrl+I, Ctrl+Shift+I |

What you move onto other clips takes their place. Nothing changes until you let go, and Esc leaves all as it was. The commands are in **Edit > Clips and Time** too.

### Places

![Two places above the song](pictures/places.png)

A place is a flag on the ruler with a name, such as *Chorus*. Right-click the ruler and choose **Add place here**, or press Ctrl+Alt+P to add one at the position, also while it plays.

Click a flag to go there. While the song plays, Evenflow waits for the next launch quantization, and the flag shows that it waits. Ctrl+Alt+Page Down and Ctrl+Alt+Page Up go to the next and the previous one. Beside the Grid, the places are listed under the next change.

Right-click a flag to rename it, give it a colour, loop from it to the next, or end playing there with **Stop Here**. Drag it to move it. **Files for each place**, in the window for [Export](#export), writes each stretch between two places to a file of its own.

### Fades and crossfades

Drag the handles at the upper corners of an audio clip to fade it in and out. Where two audio clips touch, select them and choose **Crossfade** in **Edit > Clips and Time**: each plays on a little past the cut while the other takes over. The lengths and curves can be typed in the tab **Clip**.

### One clip out of many

**Consolidate**, Ctrl+M, makes one clip of what each track has in the time selected, or of the selected clips. It sounds the same. On an Audio Track it is written to a new file in the background, and everything plays on meanwhile. The files of before stay in the Project's `media` folder.

**Reverse** plays an audio clip backwards. Do it again for the clip as it was.

## Record a performance

**Record**, left of Play, or Ctrl+R, writes what you play in the Grid onto the Timeline.

1. Press **Record**. While the transport stands, it waits for you to start.
2. Launch clips and Scenes, and move controls.
3. Press **Record** again, or stop.

Each clip that you launched is now on the Timeline, from where it started to where it ended, and each control that you moved has [automation](#automation). Tempos and time signatures that a Scene set are there as well. Press **All back to Timeline** to hear it.

- On a track that you play from the Grid, the recording replaces what the Timeline had. Tracks that stay with the Timeline keep their clips, so you can record a song track by track.
- Undo takes back the whole recording at once.
- If Evenflow crashes while you record, the [recovery copy](projects.md#autosave-and-recovery) has the recording up to when it was last written.

Sound and notes from outside are recorded at the same time, on the tracks that you arm: see [Recording](recording.md).

## Automation

Automation moves a control along the song. Each control has a **lane** for it, under its track.

To open one, right-click the control and choose **Show Automation**, or click **+ Lane** at the track. Ctrl+Shift+A shows and hides the lanes of the selected tracks. The volume of Main and the settings of Modulators have lanes too.

| To | Do this |
| --- | --- |
| Add or delete a point | Double-click |
| Move points | Drag, or the arrow keys. With Shift, the value is ten times finer |
| Bend a line | Drag it with Alt held. Double-click with Alt makes it straight |
| Keep a value until the next point | **Hold** in the point's menu |
| Draw | Switch on **Draw** and drag. With Alt it follows your hand instead of the grid |
| Stretch, scale or skew a piece | Select time in the lane and drag the handles of its frame |
| Fill a piece with a shape | Select time, then **Insert Shape** in the menu |
| Have fewer points | **Simplify** in the menu |

The control moves along with its lane. Move it by hand, and it is yours until you click **Release**, as with a [Range](modulation.md#taking-a-control-over). Offsets of Modulators go on top of the automation. A control with a Range mapping goes by that, and its lane says that it does nothing.

While a track is with the Grid, its lanes rest. Those of Groups, Returns and Main always count.

Clips that you move or copy take the automation under them along. **Automation Follows Clips** in **Edit > Clips and Time** switches that off.

### Automation in a clip

A clip in the Grid can move the controls of its track as well: select it, click **+ Clip Automation** in the tab **Clip**, and choose a control. The curve starts with the clip. With a **Length** of its own it goes round differently from the notes.

**+ Clip Modulation** adds a CV module to the track whose curve each clip draws for itself, in the Grid and on the Timeline. [Map](modulation.md) it like any other, to anything.

## Tempo and time signature

Click **Tempo** beside the ruler to open two rows, for the tempo and for the time signature.

- Double-click in a row to add a change, or press **+** to add one at the position.
- Drag it to another place, and the tempo up and down. Double-click it to type its value.
- **Ramp to the Next**, in its menu, lets the tempo go evenly to the next change.
- **Take the Tempo from This Clip**, in **Edit > Clips and Time**, makes the song follow a clip that was played freely.

Stretched clips, synced Modulators and the clocks of your modular all follow the changes. A tempo that you set in the transport bar holds against those of the Timeline until you click **Release** beside it.

## Export

**File > Export...** writes the Timeline to audio files.

1. Choose what: **Main**, **All tracks**, or **Chosen tracks**, each in a file of its own.
2. Choose from where to where: **Whole Timeline**, **Loop range** or **Selection**.
3. Choose the format, WAV, AIFF or FLAC, and the folder.
4. Click **Export**.

**Tail** goes on after the end until reverbs and delays have died away. **As a loop** puts what still sounds at the end at the beginning instead, so that the file can go round without a gap.

If the sound of a track comes from hardware, the window also has **In real time**, which is on: Evenflow then plays the range once, for you to hear, and records what the gear sends back. The files have the sample rate of the device, and the tail is as long as you set, since gear is never quite silent. Do not touch the gear until it has ended. If the sound was interrupted, the window says at which bars, and **Do it again** starts over. With **In real time** off, the export is fast, and the window tells you which tracks will lack their hardware.

- An export has what is on the Timeline. [Record](#record-a-performance) first what you play in the Grid.
- What your modular or a MIDI instrument plays cannot be in the file. The window names the tracks this concerns, and any files or plugins that are missing.
- Playing stops while the export runs, and **Cancel** ends it and leaves no file behind.
- A track's file has its volume, pan and effects, but not the effects of Main.
