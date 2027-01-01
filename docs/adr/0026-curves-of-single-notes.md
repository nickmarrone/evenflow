# A note keeps its curves itself, unchangeable and shared

With MPE each note has up to three curves: Bend, Pressure and Slide ([MPE-2](../spec/m5/03-tunings-and-mpe.md)). They belong to the note: they are moved, copied, cut and stretched with it ([MPE-3](../spec/m5/03-tunings-and-mpe.md)).

`MidiNote` holds them as `NoteCurves`, over ticks from the note's own start. A `NoteCurves` is one pointer to curves that never change; what edits them makes new ones. Copies of a note share them, two notes are the same if their curves are, and a note without any has an empty pointer.

Two other ways were open. The clip could have held the curves of all its notes in one list, with an index or a span of ticks for each note: smaller, but every tool that reorders, splits or joins notes, and every one that copies them to another clip, would have had to keep the two in step. Or the curves could have been kept as MPE has them, as controllers on channels: nearest to what comes in, but a note's curves would then depend on which notes sound beside it, and moving one note would mean dealing out channels anew.

What follows from it: a note can no longer be copied on the audio thread, since a shared pointer may free what it points to. The audio thread reads notes where the render graph has them, which outlives their use, and hands on single values (`NoteExpression`). Tools for notes need to know of the curves only where they change a note's start or its speed.
