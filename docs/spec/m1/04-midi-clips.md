# MIDI clips and the note editor

## Creating MIDI clips

- **MID-1** A MIDI clip is created empty in an empty Slot of a MIDI Track, with a default length of one bar *(proposed)*.
- **MID-2** Importing a `.mid` file into a Slot copies its notes into a new clip; the clip keeps no link to the file, and the file is not copied into the Project. A type-1 file with several tracks becomes one clip per track, placed in consecutive Slots of the same track *(proposed)*. Tempo and time signature in the file are ignored. *From milestone 4: controllers are imported too ([MID-45](../m4/02-recording.md)).*
- **MID-3** A note has a pitch (0–127), start and length in ticks, and velocity (1–127). Notes of the same pitch never overlap within a clip.

## Clip properties

- **MID-10** A MIDI clip has start, end, loop on or off, loop start and loop length (default the whole clip, loop on), name, colour, active and time signature, with the same rules as audio clips ([AUD-40](03-audio-clips.md) to [AUD-48](03-audio-clips.md)).
- **MID-11** A note that is still sounding when the clip stops, loops back or is replaced receives its note-off at that moment.

## Note editor

- **MID-20** The editor shows time across and pitch down, with a keyboard strip, and a velocity lane below the notes.
- **MID-21** Double-clicking empty space adds a note one grid step long, at the default velocity of 100 *(proposed)*; double-clicking a note deletes it.
- **MID-22** Notes are selected by clicking, by dragging a rectangle, or with a modifier to add to or remove from the selection; select-all and clear-selection commands exist.
- **MID-23** Selected notes move by dragging or by arrow keys: across in time by grid steps, up and down by semitones, or by octaves with a modifier. A modifier while dragging copies instead of moving.
- **MID-24** Dragging a note's left or right edge changes its start or its length.
- **MID-25** Moving or resizing a note over another note of the same pitch: if it covers the other note's start, the other note is removed; if it covers only the other note's end, the other note is shortened (keeps MID-3 true).
- **MID-26** Snapping uses a grid whose step the user chooses (from 1/1 to 1/64, triplets included) or follows the zoom. Snapping keeps each note's offset from the grid, so loose timing survives a move. A modifier ignores snapping while held; a toggle turns it off.
- **MID-27** Velocity is changed by dragging a note's handle in the velocity lane (several selected notes change together), by typing a value, or by a modifier-drag on the note itself. A note's colour shows its velocity.
- **MID-28** Optional preview: adding, moving or clicking a note plays it through the track's instrument.
- **MID-29** Every edit is undoable ([PRJ-30](08-project.md)).

## Live MIDI input

- **MID-40** A MIDI Track can take input from one MIDI port and channel (or all channels). While its monitor is on, incoming notes play the track's instrument along with its clips. Nothing is recorded in milestone 1. *From milestone 4: controllers are passed on, and notes recorded ([MID-41](../m4/01-inputs-and-monitoring.md)).*
