# MIDI effects

Devices that change notes on their way to the Instrument. They stand first in the chain of a MIDI Track ([TRK-1](../m1/05-tracks-and-mixer.md)) and in Layers.

## What they share

- **MFX-1** They stand in any order and number before the Instrument, or before the MIDI output where a track has one. They take the notes of clips, live notes, and notes made from CV ([TOOL-51](../m4/11-cv-tools.md)). What they make is not written into the clip; an armed track records what comes in, before them ([REC-23](../m4/02-recording.md)). A track whose notes go to another's Instrument sends them after its own effects, and a cable takes them there too. Behind the MIDI effects of a Layer notes have no voice of their own for per-voice modulation *(proposed)*.
- **MFX-2** No note is left hanging: whatever is switched, removed, stopped, located or looped, each note that was started is ended, and so it is when the effect goes.
- **MFX-3** They work on the sample and on the ticks of the transport. While the transport stands still, synced ones run at the tempo from the first key.
- **MFX-4** Their continuous settings are Destinations, they can be switched off, and have presets and states as other Devices have. *Notes to clip* writes what the effects make of the clip's notes into a new clip, and what is random as it was drawn. It plays the clip once, at the Project's first tempo and with the settings as they stand, through the effects of the track, not those of Layers; the new clip goes into the next empty Slot below, or a new Scene, and has the groove in its notes *(proposed)*.
- **MFX-5** Expression of single notes ([MPE-2](03-tunings-and-mpe.md)) goes with each note, and to every note that is made from it. Chance is drawn as [NEXT-14](../m2/01-launching.md) has it.
- **MFX-6** A track that takes its notes from another can take them before or after these effects ([TRK-26](../m2/02-routing.md)): after them unless it is asked *(proposed)*.

## Arpeggiator

- **ARP-1** Plays the held notes one after another: *Up*, *Down*, *Up and down*, *Down and up*, *As played*, *Together*, *Random* without a repeat, or *Walk*; over 1 to 4 octaves.
- **ARP-2** *Rate* 1/1 to 1/64 with dotted and triplet values, or free from 10 ms to 1 s; *Gate* 1–200 % of a step; *Swing* 50–75 %; *Repeats* of each note, 1 to 8. While the transport plays, steps in note values lie on its bars, and a key between two waits for the next; the longest rate is a bar *(proposed)*.
- **ARP-3** A pattern of 1 to 32 steps, each with on or off, velocity, octave and tie; off by default, when all steps are alike. A velocity is 1–200 % of the key's, an octave from 3 down to 3 up; the order goes on only at steps that play a note *(proposed)*.
- **ARP-4** *Hold* goes on after the keys are up until new ones are pressed. *Start again* with the first key, with every key, or with the bar (default). What only *Hold* keeps ends as the transport stops *(proposed)*.

## Chord, scale, length and random

- **CHD-1** *Chord* adds up to 6 notes to each, at −36 to +36 semitones or, with *In scale*, steps of the scale, each with a velocity of 1–200 %, and a *Strum* of 0–400 ms upward or downward, which is the time from the first note to the last; those that have not come as the key is let go do not. A pitch that is there twice sounds once *(proposed)*.
- **SCA-1** *Scale* moves each note to the nearest pitch of a scale as [NOTE-9](02-notes-and-grooves.md) has them, or leaves out those beside it; with *Transpose* of ±36 semitones, before or after.
- **LEN-1** *Note length* gives each note a length from 1/64 to 4 bars or from 1 ms to 10 s, or a share of its own; or starts notes at the release of the key. A share below 100 % shortens only the notes of clips, whose length is known as they start *(proposed)*.
- **NRN-1** *Random* changes the pitch by up to 24 semitones or steps of the scale with a chance, and the velocity by a spread, upward, downward or both; and drops notes with a chance.
- **NRN-2** *Velocity* maps 1–127 by a curve between two values, or sets one *(proposed)*.
