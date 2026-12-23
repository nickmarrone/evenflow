# Grid and mixer

## Grid

- **UI-70** A Slot shows its clip's name and which of these holds: empty with or without a stop mark, holding a clip, waiting to start, playing, waiting to stop, switched off, its file missing, selected, focused. One that waits shows the time left; one that plays, how far it is. A Slot in Build also has a small sign for a Next Action and for a launch mode other than *Trigger*; the sign of the Next Action gives way to a long name.
- **UI-71** Returns and Main stay in place at the right while the tracks scroll, in both layouts, in at most a third of the width. When there are more Returns than fit there, the Returns scroll and Main stays.
- **UI-72** A strip above the Grid shows all tracks at once: which play, wait, are muted or clip, and which are in sight. A click on a track goes to it. *+ Track* at its end adds an Audio Track, a MIDI Track, a Group or a Return.
- **UI-73** A Group folds and unfolds by the triangle at its name. Its Slots say how many clips of its tracks the Scene has and how many of them play, and launch them together.
- **UI-74** In Build a panel beside the Grid shows the next change: when it is due, on which track, and what comes. Under it are the selected clip's launch mode, launch quantization and Next Action, and *Stop all clips* and *Cancel waiting*.

## Strips

- **UI-75** A strip has the volume with its meter and clip light, Mute and Solo, pan, a row for each Send with *Pre* or *Post*, the output, and on an Audio Track the input with *Mon*, the delay, and the Macros. Where the input is another track, *Taken at* says *Pre fx*, *Post fx* or *Post*. Each kind of row can be hidden for all strips by a button beside it. When the rows are taller than their place they scroll together, Main's staying.
- **UI-76** When fewer than four of the rows find room, the strips shrink to level, Mute and Solo; *Show all rows* makes room for them again. A strip is made of parts that can also be laid out as a row, for the Timeline.

## Find

- **UI-77** Ctrl+F (Cmd+F on macOS) opens a field: part of a name finds tracks, Groups, Returns, Devices, those in Stacks included, clips and Scenes, without regard to case. The arrows choose, Return goes there and Esc leaves everything as it was. A Modulator is found by its name or its tag, such as L1, and one that still has its automatic name by the word for its kind, such as *envelope* *(proposed)*. Going there scrolls to it, unfolds the Group it is in, opens the Stack it is in, and selects it *(proposed)*.
