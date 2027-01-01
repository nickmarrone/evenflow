# MIDI effects

MIDI effects change notes on their way to the Instrument. They stand first in the chain of a MIDI Track, before the Instrument or before its MIDI output, and also work in the Layers of a [Stack](stacks.md). Click **+ Device** and choose one under **MIDI effects**. You can have any number, in any order.

They work on the notes of clips and on what you play. What they make is not written into the clip, and recording takes down what you played, not what they made of it.

| | |
| --- | --- |
| **Arpeggiator** | Plays the notes you hold one after another |
| **Chord** | Adds up to six notes to each |
| **Scale** | Moves notes into a scale, or leaves out those beside it, and transposes |
| **Note length** | Gives all notes a length, or starts them when the key is let go |
| **Random** | Changes pitch and velocity by chance, and drops notes |
| **Velocity** | Makes notes softer or harder by a curve, or all alike |

Their settings can be modulated, and they have presets. When you switch one off, no note is left hanging.

## Arpeggiator

Choose the order, how many octaves it goes over, and the **Rate**. While the transport plays, its steps lie on the bars, and a key that you press between two steps waits for the next.

- **Gate** is the length of each note, and **Swing** delays every second step.
- **Hold** goes on after you let go, until you press new keys.
- With the pattern on, each of up to 32 steps can be on or off, louder or softer, in another octave, or tied to the one before. Click a step to switch it, drag it up or down for its velocity, and right-click it for the rest.

## Chord, Scale and Random

Each shows the notes that go in and come out on a small keyboard. With **In Scale** on, Chord counts in steps of the scale, so that each chord fits. **Strum** spreads its notes over up to 400 ms.

## Write down what they make

Right-click in the note editor and choose **Transform > Notes to Clip**. Evenflow plays the clip through the effects of the track once, and puts the notes into a new clip in the next empty Slot below.

A track that takes its notes from this one gets them after the effects. Choose **Before its MIDI effects** in the menu of its input for the notes as they were.
