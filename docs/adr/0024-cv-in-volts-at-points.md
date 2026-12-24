# One graph of CV modules, in volts, worked out at points, replaces modulation

CV comes in milestone 4 ([spec](../spec/m4/11-cv-tools.md)): modules with several inputs and outputs, gates, and notes made from CV. What there is, `DestinationValues`, was made for Sources with one output that move parameters. It holds a member for each kind of Modulator, knows triggers as calls beside the signal, and works everything out on every frame. It could be stretched to modules. The user decided on 2026-12-24 that existing Projects and what exists are no reason to compromise, so it is replaced as a whole, and nothing of the old way stays beside the new one.

**One graph.** Everything that moves something over time runs in it: LFOs, envelopes, followers, sequencers, Clip Modulation, Macros, automation, notes and hardware as inputs, and every new module. Two graphs side by side would each need an order, latency and loops, and a loop through both would have no order at all. The graph alone knows the order, closes loops, lines CV up with latency, and carries what runs across an edit.

**Modules behind one interface.** A module says which ports it has, and runs over a stretch of the block; it knows nothing of who is connected. Its settings are ports as well, so whatever can be set can be patched. A new module is a file of its own and a line in a list; the graph does not change for it.

**In volts.** A value is its voltage, an octave is one volt everywhere, and each output has a range beside it, as in a modular. Nothing is converted between modules. Only where a cable moves a control is the voltage taken as a part of its output's range. A scale of −1 to +1 inside, with volts at the hardware, was the alternative: every Quantizer and mixer would have to know the scale, and an octave would be wrong wherever one forgot it.

**At points, with jumps.** A signal has a value every 16 frames, on frames fixed in the song whatever the buffer, with straight lines between, and jumps that have a frame of their own. A gate is a signal that only jumps, so it goes wherever CV goes; the input decides whether it reads a voltage or on and off. A module that needs it, such as an LFO above 40 Hz, may ask for every frame, and its cables then carry that. Working out everything on every frame costs up to sixteen times as much for what nobody hears. Gates as a second kind of signal could not be mixed, delayed or sent out like the rest.

**Loops are 16 frames late.** The modules of a loop run in turns from point to point, so that what closes it is one point late. A block of delay, as modulation had, would be simpler, but then a patch that feeds itself sounds different with each buffer size, and in an export.

**A starting gate is a cable.** There is no trigger setting under the hood. Notes, launches and the transport are modules with gate outputs.

**Voices are lanes.** A signal has one lane, or one for each voice of a track. A module runs once for each lane. The new modules have one lane for now, as the spec says, but the graph does not need to change when that does.

**Notes are not CV.** A cable that carries notes is a route of notes. Which of the two a cable is, is decided when its ends are joined, and saved.

**What follows.** The Project file gets modules, ports and cables in place of Modulators, Sources, triggers and Amounts. Projects made before do not open with their modulation. The tests of modulation are checked against the spec one by one and rewritten where it says something new, instead of being kept as they are.
