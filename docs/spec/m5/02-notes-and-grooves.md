# Working on notes, and grooves

This adds to the [note editor](../m1/04-midi-clips.md). Every tool here works on the selected notes, or on all notes of the clip when none is selected, on clips in Slots and on the Timeline, and is one undo step.

## Tools for notes

- **NOTE-1** *Quantize* moves starts, ends or both to a grid of 1/4 to 1/64, triplets included, by a strength of 0–100 %. *Swing*, 50–75 %, moves every second step of the grid. Notes nearer to a step than a set part of it can be left as they are *(proposed)*. A note never gets shorter than 1/128, and one whose end would come to its own step lasts until the next *(proposed)*. Where two of one pitch would come to the same step, the nearer one does and the other stays; one that reaches into the next of its pitch ends there *(proposed)*.
- **NOTE-2** *Humanize* moves starts by up to 30 ms and velocities by up to 30, at random, evenly to both sides *(proposed)*. The same clip gives another result each time; undo and again tries another.
- **NOTE-3** A note can be *switched off*: it stays in the clip, looks so, and makes no sound.
- **NOTE-4** *Split* cuts notes at the pointer, or into 2 to 16 equal parts. *Join* makes one of neighbours of the same pitch, with the velocity of the first: over gaps too if the notes were selected, only those that touch if none was *(proposed)*.
- **NOTE-5** *Transform*: transpose by semitones or by steps of the scale; turn upside down around a pitch; reverse in time; make half or twice as long; make legato; set all lengths; velocities raised, scaled, or drawn from one value to another. Reversing mirrors controller curves and curves of single notes ([MPE-4](03-tunings-and-mpe.md)) too. With notes selected, *reverse* and *half* or *twice as long* work within the time these take and leave the controllers alone; with none selected they work on the clip, with its length, its loop and its controllers *(proposed)*.
- **NOTE-6** Each note may have a *chance* of 0–100 %, default 100, with which it plays at each pass, a *velocity spread* of 0–127 that is added at random, and *repeats*, 1 to 16 within its length. What is drawn is the same each time the Project is played from the start in the same way ([NEXT-14](../m2/01-launching.md)). The chance is drawn once for a note with all its repeats, the velocity for each of them. A pass on the Timeline draws the same wherever in it playing begins, and anew when the loop range comes round *(proposed)*.
- **NOTE-7** Notes may be put in a *chance group*, of which one plays at each pass, by their chances as weights *(proposed)*. Only notes that start in what the clip plays are in the choice. Consolidated, each pass keeps a group of its own.
- **NOTE-8** *Fold* shows only the pitches that the clip uses, or only those of the scale. A note beside the scale is still shown *(proposed)*.
- **NOTE-9** A clip may have a *scale*: a root and one of a list of at least 15, or the user's own choice of the 12 pitches. The Project has one that new clips take over. The editor tints the pitches of the scale, and *Fit to scale* moves notes to the nearest one, down where two are as near. It is a help for editing and changes no sound by itself.
- **NOTE-10** *Make notes* writes notes into the time that the selected notes take, or without any into what the clip plays *(proposed)*: *Rhythm* spreads a number of hits as evenly as it goes over a number of steps, turned by an offset; *Line* walks at random over the scale between two pitches; *Chords* puts chords of the scale on a grid *(proposed)*. What it makes are ordinary notes. Its settings stay open for another try until the user goes on.
- **NOTE-11** The notes of several clips can be seen together, those of one of them being edited and the others behind it in grey *(proposed)*: those of its Scene, or those that the Timeline plays at the same time.

## Grooves

- **GRV-1** A *groove* is a pattern of 1 to 4 bars that says for each step of its grid how far a note there is moved and how its velocity changes. It has no sound of its own.
- **GRV-2** A groove is made from a clip: from its notes, or from the transients of an audio clip ([AUD-51](../m4/05-transients-and-stretch.md)), against a grid the user chooses. It is saved in the user's folder beside the presets ([DEV-5](../m2/05-devices-and-presets.md)) and copied into a Project that uses it. Evenflow comes with swings at 1/8 and 1/16 made for it.
- **GRV-3** A clip has a groove or none, with *Timing* and *Velocity*, −100 to +200 %, *Quantize first*, 0–100 %, and *Random*, 0–100 %. It is applied as the clip plays; the notes stay where they are, and the editor shows as outlines where they are heard ([Q4](open-points.md#q4)).
- **GRV-4** The Project has a *Groove amount*, 0–130 %, default 100, that scales the timing of all, and is a Destination.
- **GRV-5** *Write groove* puts the notes of a clip where they are heard and takes the groove away.
- **GRV-6** An audio clip in *Slices* gets the timing at its cuts, live. In the other modes a groove can only be written, as Anchors at its transients ([AUD-60](../m4/05-transients-and-stretch.md)).
- **GRV-7** A groove counts from the bar of the Timeline or, in a Slot, from the start of the clip. A note is never moved past the end of its clip or before what plays now: one moved ahead of a launch sounds with it.
