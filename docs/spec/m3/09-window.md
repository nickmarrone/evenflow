# The window

This adds to [the new look](../look/README.md), whose rules hold here too: the layouts, the look, the keyboard and screen readers. [Frame 8](../../design/frame-8-room-for-later-1920x1080.png) of the design shows the place of the Timeline. The details need [drawings](tickets.md#413) of their own, approved as those of the look were, before they are built.

## The view

- **UI-120** The switch *Grid | Timeline* stands above the Scenes, in both layouts ([UI-51](../look/01-window.md)). It changes what the middle of the window shows and nothing else: not the sound, the selected track, the lower area or what a track is with ([GRID-60](02-grid-and-timeline.md)). Ctrl+T (Cmd+T on macOS) does the same *(proposed)*. The view used last is remembered on the computer.
- **UI-121** In the Timeline tracks are rows, in the order, colours and Groups of the Grid. At the left of each stand its name, level, volume, Mute and Solo, made of the parts of its strip ([UI-76](../look/02-grid-and-mixer.md)); a track that plays CV shows its voltages there. Returns and Main stay at the right with their strips, as in the Grid ([UI-71](../look/02-grid-and-mixer.md)). Rows can be made higher and lower, one or all.
- **UI-122** A clip shows its name, its colour, its waveform or notes, its fades and where its loop comes round, and whether it plays, is switched off, reversed or has its file missing. As narrow as it gets, it stays at least 3 points wide *(proposed)*.
- **UI-123** A track with the Grid looks so in the Timeline: its clips are outlines without fill, its head names the clip it plays, and beside it stands *Back to Timeline*, dashed with the time left while it waits. In the Grid, a track with the Timeline has a sign in its head and shows the name of the Timeline clip that plays; one that is with the Grid while its Timeline has clips has *Back to Timeline* there too. *All back to Timeline* is beside the *Grid | Timeline* switch, and is there only while a track with clips or lanes on the Timeline is with the Grid.
- **UI-124** Over the rows is a ruler, in bars and beats or in minutes and seconds. A click on it locates ([TR-15](01-timeline.md)), and the position in the transport bar can be typed. Above it is the loop range, whose ends and middle can be dragged, with its switch, and rows for the changes of tempo and time signature, which can be folded. The position is a line through all rows.
- **UI-125** Ctrl+wheel zooms in time around the pointer, Shift+wheel scrolls sideways, and commands show the whole Timeline or the selection. *Follow* keeps the position in sight while playing. It is on by default and waits while the user scrolls elsewhere, until the next Play or a click on it. View and zoom are remembered for each Project on the computer *(proposed)*.
- **UI-126** Under a row its lanes can be opened, one under the other, each with its parameter's name, its value and its own height. A list offers every parameter of the track, those with automation first, and *Show all with automation* opens these for all tracks. Lanes of Returns and Main open as rows at the bottom. A lane that rests, one whose control is held and one that a Range keeps from counting ([AUT-8](04-automation.md)) each say so in words and look different.
- **UI-127** A control that automation drives has a sign of its own, a small bent line, beside the tags of Sources ([UI-92](../look/04-modulation.md)). A click on it opens the lane. Held, it looks as one held against a Range ([MOD-24](../look/04-modulation.md)), with the value of the lane as a dashed mark.
- **UI-128** The panel of the next change ([UI-74](../look/02-grid-and-mixer.md), [UI-101](../look/05-perform-and-lock.md)) counts clips of the Timeline that start on tracks with it, and tracks that wait to go back. The strip of all tracks ([UI-72](../look/02-grid-and-mixer.md)) shows what plays from either; a click in the Timeline scrolls to the row.

## Around it

- **UI-129** The Clip tab ([UI-85](../look/03-lower-area.md)) shows a clip of the Timeline as one of a Slot, with its position, length and fades in place of the part for launching. Under the waveform or the notes a choice shows a curve of Clip Automation or of Clip Modulation, with *+ Clip Automation* and *+ Clip Modulation*. The Source tab shows the curve of a Clip Modulation Source for the clip that is selected.
- **UI-130** *Record* stands left of Play, apart from it, as in the design. While it is on it says so in words and shape, and *Waiting* until the transport runs. When a recording ends, the status bar says which tracks have it and offers *All back to Timeline*.
- **UI-131** In Perform the Timeline has larger rows and names: a clip's name is 22 points high where the row has room, and at 1440 × 800 with one row of controls in the lower area at least six tracks are in sight *(proposed)*. Lanes are closed in Perform. Clicks and keys do the same as in Build.
- **UI-132** *Lock* ([UI-110](../look/05-perform-and-lock.md)) holds back every edit of this milestone: of clips, points, fades, curves, the loop range, changes of tempo and time signature, and starting to record. It never holds back locating, the loop's switch, *Back to Timeline*, taking over and *Release*, *Follow*, zooming and exporting ([UI-111](../look/05-perform-and-lock.md)). A recording that runs when Lock is switched on goes on, and can be ended *(proposed)*. *From milestone 4: an empty Slot of an armed track can still be recorded into ([UI-154](../m4/09-window.md)).*
- **UI-133** *Patch view* works in the Timeline: the controls in the heads of rows and the heads of open lanes have jacks, and Clip Modulation Sources have theirs with the others ([UI-94](../look/04-modulation.md)).
- **UI-134** *Find* ([UI-77](../look/02-grid-and-mixer.md)) finds clips of the Timeline too, says at which bar they are, and goes to them in the Timeline.
- **UI-135** In a window that gets smaller, what [UI-53](../look/01-window.md) says of the Grid holds for the Timeline. At 1280 × 720 the ruler and at least four rows are in sight *(proposed)*.
- **UI-136** *Export...* in the File menu opens a window with the choices of [Export](07-export.md), the names and sizes of the files to come and what will be missing from them, then the progress.

## Keyboard

- **UI-137** The keys of the Timeline, besides those there are ([UI-20](../m1/10-ui.md), [UI-64](../look/01-window.md)), all *(proposed)*, with Cmd for Ctrl on macOS:

  | Keys | |
  |---|---|
  | Ctrl+T | Grid or Timeline |
  | Ctrl+R | Record |
  | Home, End | To tick 0, to the end of the Timeline |
  | Ctrl+Shift+L | Loop range on or off |
  | Ctrl+Alt+L | Set the loop range to the selection |
  | Ctrl+B | *Back to Timeline* for the selected tracks |
  | Ctrl+Shift+B | *All back to Timeline* |
  | Ctrl+K | Split |
  | Ctrl+M | Consolidate |
  | Ctrl+X, C, V, D; Delete | Cut, copy, paste, duplicate, delete |
  | Ctrl+Shift+A | Show or hide the lanes of the selected track |
  | Ctrl+Shift+R | *Release all* |

- **UI-138** Without the mouse, the arrows go from clip to clip in a row, and from row to row. Shift with an arrow makes a time selection, by the grid. A clip says its name, track, position and length to screen readers, and a point its parameter, position and value ([UI-65](../look/01-window.md)).
- **UI-139** Everything in this milestone can be reached by mouse and from the keyboard, and has a row in the [window tests](../../../tests/ui/controls.md) ([UI-66](../look/01-window.md)).
