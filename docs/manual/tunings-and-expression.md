# Tunings, and expression for single notes

## Tunings

Without a tuning, notes are in equal temperament with A at 440 Hz. To use another one:

1. Choose **File > Tuning...**.
2. Beside **Tuning of the Project**, click **Load...** and choose a scale file (`.scl`). If a keyboard mapping (`.kbm`) with the same name lies beside it, Evenflow takes that too.
3. To move everything, set the **Reference**, which is the frequency of A. A keyboard mapping brings its own.

A MIDI Track can have another tuning than the Project: select it, and choose one at **Tuning of the track**. Files you have loaded are in the list for every Project, and in the [browser](browser.md). **Your tunings...** renames them or moves them to the trash; a Project keeps the tuning it uses.

The tuning counts for notes that start from then on.

| What plays the notes | |
| --- | --- |
| The [pitch and gate device](cv-and-sync.md#play-notes-over-cv) | Puts out the voltage of the tuning |
| A plugin that can tune single notes | Is in tune by itself |
| Any other plugin, and MIDI outputs | Switch **By pitch bend** on, and set **Bend range** to the same value here and in the instrument. It has to play 15 channels, each with a bend of its own |

**Not in the tuning** lists the tracks whose instrument still plays equal temperament.

The Quantizer among the [CV modules](cv-modules.md) has the switch **By Tuning**, which makes voltages go to the degrees of the Project's tuning.

## Controllers with expression (MPE)

Some keyboards let each finger bend, press and slide its own note. Evenflow calls these *Bend*, *Pressure* and *Slide*.

1. In **Settings... > MIDI**, tick **MPE** for the input. A controller that announces itself needs no tick.
2. Play. Each note has its own expression, in plugins that can do it, and over CV.

If an Instrument cannot give each note its own, all of them follow the newest note, and the list of problems says so.

They are recorded with the notes. To see and edit them, open the clip and choose **Note** below the notes, then *Bend*, *Pressure* or *Slide*. The points belong to the selected note, and the bend also shows as a line over the notes. **Thin** and **Clear**, under **Expression** in the menu of the notes, work on all that are selected.

![The middle note of a chord bends up](pictures/note-bend.png)

### On the modular

The pitch and gate device adds each note's bend to the pitch of its voice, and can send **Pressure** and **Slide** to outputs of their own. All of them, and the speed at which a key was let go, can also [modulate each voice](modulation.md).

### To and from other gear

Choose **MPE** in the list of channels of **MIDI out** to send a track to an instrument that understands it. For a `.mid` file with expression, say so at **MIDI files with several channels** in **Settings... > General** before you import it.
