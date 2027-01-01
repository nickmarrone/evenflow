# Tempo sync, places and recorded voltages

## Tempo sync over the network

- **SYNC-19** *Tempo sync* joins Evenflow with other programs and gear on the local network that speak Link ([Q7](open-points.md#q7)): they share a tempo and the beat, and whoever changes the tempo changes it for all. It is off at first, a switch in the transport bar shows how many others there are, and it is not saved with the Project.
  - *Detail (proposed).* The button in the bar, and *Tempo sync* in the menu *Edit*, open its window. The protocol tells how many others there are, not their names.
- **SYNC-20** With it on, playing starts on the shared bar, *Quantum* long (1 to 32 beats, default the Project's bar), and stays within 1 ms of it as it is heard, latencies counted. The transport moves toward the shared beat as it does toward a MIDI clock ([SYNC-12](../m1/07-cv-and-sync.md)), without a jump.
  - *Detail (proposed).* Playing from within a bar starts as far into the shared one. With nobody else there it starts at once, and the shared bar with it. There is no count-in. Where the position jumps or the loop goes round, the beat stays shared and the bar may not be.
- **SYNC-21** *Start and stop together*, off by default, passes on Play and Stop in both directions.
  - *Detail (proposed).* What the others did before both had it on is left as it is.
- **SYNC-22** A tempo change on the Timeline or from a Scene is given to the others. A tempo from them holds the Project's tempo against the Timeline, which *Release* gives back ([TMP-11](../m3/06-tempo.md)) *(proposed)*.
- **SYNC-23** Tempo sync and following a clock ([SYNC-10](../m1/07-cv-and-sync.md)) exclude each other: switching one on switches the other off, and says so. MIDI and CV clocks go out as always. Without a network it plays on by itself.
  - *Detail (proposed).* Switching *Tempo sync* on takes *Sync* from the MIDI input, or the clock from the CV inputs, in the settings.

## Places

- **TLN-14** A *place* is a named point of the Timeline, on the ruler. The user adds one at the position, also while it plays or records, names, moves and deletes it; each is an undo step. *Insert time* and *Remove time* ([TED-16](../m3/03-editing.md)) move places with the music; a place in the time that is removed goes with it. There is at most one place at a position *(proposed)*.
- **TLN-15** Clicking a place, its key or its pad goes there: at once while stopped, and on the next boundary of the global quantization while playing, where it waits visibly until then. The end of the loop range counts as a boundary. Going to the one that waits a second time, or *Cancel Pending Launches*, lets go of it. The first nine places have commands, which keys and pads can be mapped to *(proposed)*.
- **TLN-16** *Previous place* and *Next place* have keys. The loop range can be set from a place to the next one, and an export can be made for each stretch between places ([EXP-3](../m3/07-export.md)); what comes before the first place is a stretch as well *(proposed)*.
- **TLN-17** *Find* finds places by name. A place may have a colour and, with *Stop here*, ends playing when it is reached *(proposed)*.

## Recording voltages

- **REC-40** An output of any CV module, a Hardware CV in or the CV of a Destination can be recorded: into a lane, as points thinned to within 0.1 % of the span, or into a clip as Clip Modulation ([CLM-1](../m3/05-clip-envelopes.md)).
- **REC-41** It is armed at the output it comes from, and is recorded with everything else by *Record*, *Punch* and count-in, as one undo step.
- **REC-42** A gate is recorded as jumps on their sample. A voltage that moves faster than the points of CV ([TOOL-38](../m4/11-cv-tools.md)) is recorded only as sound: *Record as audio* puts it on an Audio Track, in volts against the span, which a CV level can play back with less than 1 mV of error.

## CV modules with a copy for each voice

- **TOOL-73** Every CV module can be *per voice* on a MIDI Track or a Stack in one, as the LFO is ([VOX-1](../m2/04-modulators.md)), if none of its inputs comes from something that is not. *Keyframes*, the Scope and Hardware CV in stay single.
- **TOOL-74** A cable between two modules that are per voice carries each voice for itself. Into one that is not, it is heard through the most recent note ([VOX-4](../m2/04-modulators.md)), and is marked *mono*.
- **TOOL-75** A copy is made when its note starts and ends with its voice ([VOX-7](../m2/04-modulators.md)). No memory is taken on the audio thread: copies for 64 voices are there from the start.
