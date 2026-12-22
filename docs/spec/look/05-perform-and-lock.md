# Perform and Lock

## Perform

- **UI-100** In Perform the Slots, Scenes and track names are large: a clip's name is 22 points high, to be read from about 1 m on a 13-inch screen. At 1440 × 800 it shows eight Scenes with one row of controls in the lower area, seven with two. The strips have level, Mute and Solo, the Returns' included.
- **UI-101** The next change on any track is shown large: the time left, the track, what plays and what comes. A row above the Scenes shows for each track with a Next Action that waits how long it is until then, and what comes. *Stop all clips* and *Cancel waiting* are under it.
- **UI-102** Each CV output shows its voltage, its place within the span set for it ([CV-2](../m1/07-cv-and-sync.md)) with 0 V marked, and when it is clipping.
- **UI-103** The lower area has two tabs of the selected track, *Controls* and *Devices*. *Controls* has the Macros of the first Stack in its chain, then the controls the user chose, in the order they were chosen *(proposed)*. More rows show when the area is made taller.
- **PRJ-43** *Show in Perform*, in the right-click menu of every control that can be a Destination, puts it in *Controls* of its track or takes it out. A track can have 16 of them, Macros not counted *(proposed)*. They are saved in the Project and each change is an undo step. One whose Device is removed goes with it, and comes back with it when that is undone. A copy of a track has its own. A Project without any opens as before, and the document's schema version stays as it is.
- **UI-104** *Devices* has each Device of the chain with its on/off switch, its *Freeze* where it has one, and *Clear* for a Device that holds sound; beside them *Clear sound* for the whole track ([SIG-6](../m2/02-routing.md)). *Clear* does for one Device what *Clear sound* does for a chain.
- **UI-105** *Still sounding*, under the next change, lists each track, Group, Return and Main that sounds though none of its clips plays, and every Device that is frozen or has a feedback of 100 % or more, even while a clip plays. Each has its own *Clear*, which for a frozen Device also switches *Freeze* off, as one undo step *(proposed)*. The list is there only when there is something in it. What is quieter than -60 dBFS does not count as sounding *(proposed)*.

## Lock

- **UI-110** *Lock* is a switch against accidental edits, in both layouts. With it on, nothing can be added, moved, deleted, renamed, duplicated, pasted, imported, grouped or mapped, no clip, note, Anchor or zone changes, and Undo and Redo do nothing *(proposed)*. Whatever it holds back says so in the status bar and changes nothing.
- **UI-111** Lock never holds back playing: launching and stopping, the transport, tempo, volume, pan, Sends, Mute and Solo, the settings of Devices and Sources, Macros, taking over and *Release*, *Clear sound* and *Stop all sound* work as always, and so do saving, selecting and finding. Changing the layout does not change it. It is off when Evenflow starts, and not saved in the Project *(proposed)*.
