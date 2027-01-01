# Tunings, and expression for single notes

## Tunings

- **SCL-1** A *tuning* gives each of the 128 notes a frequency. It is read from a scale file (`.scl`), alone or with a keyboard mapping (`.kbm`). Without one, notes are in equal temperament with A at 440 Hz, and nothing is different from before, bit for bit.
- **SCL-2** A file that breaks the format is refused, with the line that is wrong. Without a mapping, note 60 is the first degree and sounds at 261.626 Hz. A key that the mapping leaves out is silent.
- **SCL-3** The Project has one tuning, and a MIDI Track may have another ([Q5](open-points.md#q5)). The files are copied into the Project. *Reference*, 400–480 Hz, moves equal temperament as well.
  - *Detail (proposed).* There is one *Reference* for all tunings of the Project; a keyboard mapping has its own frequency, and is not moved. Files that are loaded are copied into a folder of the user's, from which they can be chosen for any Project; a mapping with the name of its scale goes along with it. The window *Tuning*, in the menu *File*, shows them.
- **SCL-4** The pitch and gate device puts out the voltage of the tuning, 1 V per octave, on top of which bend, transpose, fine tuning and the pitch table ([TUN-9](../m4/07-tuner.md)) work as before. It is right within 0.1 cent before the interface.
- **SCL-5** A plugin that takes a tuning for single notes gets it with each note: CLAP by its tuning expression, VST3 by its note expression for tuning. Notes keep their numbers.
- **SCL-6** For other plugins and for MIDI outputs the user can choose *By pitch bend*: each note goes on a channel of its own with the nearest key and a bend, for up to 15 notes at once, with the bend range that is set on both sides, default ±2 semitones *(proposed)*. Without it the track says that its Instrument is not in the tuning.
  - *Detail (proposed).* Notes go on channels 2 to 16, each on the one that has been silent for longest; a sixteenth ends the one that started first. The track's own pitch bend is added to each note's, within the same range, and its other controllers go on channel 1. The problem list says which Instruments, Hardware Instruments and MIDI outputs are not in the tuning.
- **SCL-7** A change of tuning reaches notes that start after it; what sounds keeps its pitch *(proposed)*. In a groove, a Quantizer and *Fit to scale*, notes stay notes: only their pitch is tuned.
- **SCL-8** The Quantizer ([TOOL](../m4/11-cv-tools.md)) can use the tuning's degrees in place of semitones, for CV *(proposed)*.
  - *Detail (proposed).* It is the switch *By Tuning*, and goes by the Project's tuning. Notes that the Quantizer sends are the keys of these degrees, as they are tuned where they are played.

## Expression for single notes (MPE)

- **MPE-1** A MIDI input can be set to *MPE*. A controller that says so itself is taken at its word: its zones, their channels and bend ranges are read from it. Otherwise it is the lower zone with 15 channels, ±48 semitones for a note and ±2 for the zone.
  - *Detail (proposed).* The switch *MPE* of the input is in *Settings*, *MIDI*. What a controller says counts without it, until the switch is changed. The bend of the whole zone is the track's pitch bend, as from any other controller.
- **MPE-2** Each note then has three curves of its own: *Bend* in semitones, *Pressure* and *Slide*, 0–100 %, and a release velocity. A key's own pressure (polyphonic aftertouch) from any controller is its Pressure too.
  - *Detail (proposed).* A note that nothing is said of has no Bend, no Pressure and a Slide of 50 %. Its curves are kept beyond its end when it is made shorter, and are there again when it is made longer. The repeats of a note share its curves, each its part of them.
- **MPE-3** They are recorded with the notes ([REC-23](../m4/02-recording.md)), thinned so that Bend is right within 1 cent and the others within 1 of 128 steps *(proposed)*, and are part of the note: moved, copied, cut and stretched with it.
  - *Detail (proposed).* Values that come in within 50 ms of each other are joined by straight lines; after a longer rest the value jumps.
- **MPE-4** The editor shows Bend as a line through the note and the other two in a lane under the notes, with those of the selected notes in front. They are drawn and edited as a clip's curves are ([CLA-3](../m3/05-clip-envelopes.md)), and can be cleared or thinned.
- **MPE-5** They reach a plugin note by note: CLAP by its note expressions; VST3 by its note expressions for tuning and by those the plugin maps to Pressure and Slide; or, where a plugin asks for it, as MPE on channels. An Instrument that can do none of these gets those of the most recent note, as VOX-4 has it, and the track says so.
  - *Detail (proposed).* That is said in the problem list, once the track has expression in its clips or listens to an input that is set to MPE. A VST3 plugin that maps nothing to Pressure gets it as the pressure of the key. As MPE a plugin gets the lower zone with 15 channels and ±48 semitones.
- **MPE-6** Per-voice modulation ([VOX-3](../m2/04-modulators.md)) reaches a VST3 plugin voice by voice for its volume, pan and tuning in the same way. Its other parameters stay *mono*, since the format has nothing for them.
  - *Detail (proposed).* A VST3 plugin that has these note expressions shows them as three more parameters, *Each note's volume*, *pan* and *tuning*. They are Evenflow's: the Project keeps what they are set to.
- **MPE-7** *Bend*, *Pressure*, *Slide* and the release velocity are per-voice CV of every MIDI Track beside those of [VOX-2](../m2/04-modulators.md). The pitch and gate device adds Bend to each voice's pitch, and can send Pressure and Slide of each voice to outputs of their own.
- **MPE-8** Where a clip starts in the middle of a note's curve, stops, or is cut, the rules of [MID-44](../m4/02-recording.md) hold for each note.
- **MPE-9** A track sent to a MIDI output can go out as MPE, with the zone and bend range that are set. A `.mid` file recorded with MPE is imported as such if the user says so.
