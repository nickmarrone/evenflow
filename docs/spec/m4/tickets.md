# Tickets for milestone 4

A split into pull requests, in the order to do them. Each names its issue. T35 to T44 and T49 to T57 are CV, listed in the order to do them, under [#510](https://github.com/nickmarrone/evenflow/issues/510): the user settled the model on 2026-12-24 ([Q18](open-points.md#q18)) and approved the text of [CV](11-cv-tools.md). The user settled the [open points](open-points.md) on 2026-12-23, and the last of them on 2026-12-24.

Useful early: after T8 sound and notes can be recorded in the window, after T10 with a count-in, after T13 in takes, and after T15 looped in Slots. After T20 the modular is in time, after T22 long songs play, after T27 drums can be stretched as Slices, after T31 songs with hardware can be exported, and after T34 oscillators are in tune. After T41 the CV modules are there. T16 and T17, T18, T21, T24 to T28, T32 to T34, and T35 to T44 with T49 to T56, can be moved.

Five decisions have an ADR: how takes are kept ([0020](../../adr/0020-takes-in-rows-beside-the-clips.md), T11), how recordings are written ([0021](../../adr/0021-recordings-written-in-place.md), T5), that the mix waits for hardware ([0022](../../adr/0022-the-mix-waits-for-hardware.md), T20) how long sound is held ([0023](../../adr/0023-long-sound-at-fixed-addresses.md), #497) and how CV is worked out ([0024](../../adr/0024-cv-in-volts-at-points.md), T35). Every ticket puts its tests into [coverage.md](coverage.md) in place of *Not built yet*. The check of milestone 3 with a modular is done together with the one of this milestone ([#514](https://github.com/nickmarrone/evenflow/issues/514)).

### T1

**One place for the words of the Stretch modes**

- *Issue:* [#476](https://github.com/nickmarrone/evenflow/issues/476)
- *Requirements:* none of its own
- *Blocked by:* nothing

A refactoring that was put off to this milestone. The words for a mode, and the rule of when a clip can be transposed, are each written in several places; a third mode would add to all of them. `AudioClip::can_transpose()` and one table of words, as `SettingWord` has it for others.

- [ ] The rule and the words exist once
- [ ] No test's expectation changes, and `project.json` is the same

### T2

**Drawings of recording, takes and hardware**

- *Issue:* [#477](https://github.com/nickmarrone/evenflow/issues/477)
- *Requirements:* none of its own
- *Blocked by:* nothing

Drawings in the design's file and with its scripts, as for the Timeline: *Arm* and input levels in rows and strips, *Record* with its menu and every state, a Slot that records, take rows, the Clip tab with transients and Slices, the cards of the Hardware Devices, the tuner, and the settings, in both layouts and at 1280 × 720. The user approves them before anything of them is built.

- [ ] Every control of [the window's file](09-window.md) has a place
- [ ] The check of contrast and sizes passes, and all states differ in grey
- [ ] The user has approved them

### T3

**A track hears a hardware input**

- *Issue:* [#478](https://github.com/nickmarrone/evenflow/issues/478)
- *Requirements:* IO-7, IO-8, TRK-31, TRK-32, TRK-34, TRK-35, TRK-36, TRK-37, TRK-38, TRK-39
- *Blocked by:* nothing

`AudioInput` gets a hardware input by name beside a track and a plugin's output, and the monitor of three states that `MidiMonitor` has. The device's inputs reach `AudioBlock::inputs` already, and nothing reads them. Arming is a state of the engine, not of the document. With a plain choice in the strip's *Input* row, so that it can be used at once.

- [ ] A stereo and a mono input come out of Main bit for bit through an empty track
- [ ] Every line of *Auto* has a test, for sound and for notes
- [ ] A Project opened without the input keeps its name
- [ ] RealtimeSanitizer is content

### T4

**How late the inputs are**

- *Issue:* [#479](https://github.com/nickmarrone/evenflow/issues/479)
- *Requirements:* LAT-6, LAT-7, TEST-18
- *Blocked by:* T3

Ask JACK and JUCE for the capture latency beside the playback latency that LAT-3 has, measure with a test sound, keep the correction in the settings. The loopback device gets latencies that it reports or hides.

- [ ] Through the loopback the hidden latency is found to the sample
- [ ] Without a cable, or on a noisy one, it says so and changes nothing
- [ ] On the UltraLite three measurements agree, or it is written down that they do not

### T5

**A recorder that never waits**

- *Issue:* [#480](https://github.com/nickmarrone/evenflow/issues/480)
- *Requirements:* REC-26, REC-29, REC-30, REC-31, TEST-19
- *Blocked by:* T3

The engine's part: a store in memory for each input, a thread that writes it, and a WAV file that grows and can be read at any moment. `AudioFileWriter` writes a finished file under another name, so this is a second way to write one, with shared code for the head.

- [ ] With a disk that stands still for 10 s, 32 inputs are in their files complete
- [ ] A full disk, then room again: nothing is missing
- [ ] A file over 4 GB, and one that was never finished, are read by our reader

### T6

**Record sound into the Timeline**

- *Issue:* [#481](https://github.com/nickmarrone/evenflow/issues/481)
- *Requirements:* REC-10, REC-12, REC-14, REC-15, REC-16, REC-17, REC-18, REC-27, REC-32, REC-33, REC-35, REC-36, REC-37
- *Blocked by:* T4, T5

`Recording` gets what the inputs bring beside the events it has. The clip is made at the end, and written into the recovery copy meanwhile. Until T11 what gives way is gone but for undo.

- [ ] Scenario 44 passes at every buffer size
- [ ] Performance and inputs recorded together are one undo step
- [ ] A dropout, a device that goes away and a changed buffer size keep what there was, in its place

### T7

**Record notes into the Timeline**

- *Issue:* [#482](https://github.com/nickmarrone/evenflow/issues/482)
- *Requirements:* REC-23, REC-24, REC-25
- *Blocked by:* T6

What `live_midi_` plays goes to the recorder too, with the frame it arrived on.

- [ ] A note played on a click that is heard is on its tick within one sample
- [ ] Held notes at the start, the end and across a locate come out as the spec says
- [ ] With *Add notes*, the clip that is there keeps its other notes

### T8

**Recording in the window**

- *Issue:* [#483](https://github.com/nickmarrone/evenflow/issues/483)
- *Requirements:* UI-140, UI-141, UI-142, UI-143, UI-144, UI-146
- *Blocked by:* T2, T6, T7

*Arm*, levels, *Record* and its menu, the growing clip, and every message.

- [ ] A window test arms a track, records from the loopback and sees the clip
- [ ] Each state of *Record* differs in grey and says itself in words
- [ ] What fails in T5 and T6 is said where the spec has it, without a dialog

### T9

**A recording survives**

- *Issue:* [#484](https://github.com/nickmarrone/evenflow/issues/484)
- *Requirements:* REC-28, REC-34, PRJ-50, TEST-20
- *Blocked by:* T6, T7

A folder for a Project without one, notes and moves written to the disk every few seconds, and what is found after a crash.

- [ ] Killed at a hundred random moments, never more than 5 s are missing
- [ ] The same in a Project that was never saved, which the first save then moves
- [ ] No file of a recording is ever deleted without being asked for

### T10

**Count-in and Punch**

- *Issue:* [#485](https://github.com/nickmarrone/evenflow/issues/485)
- *Requirements:* REC-19, REC-20, REC-21
- *Blocked by:* T8

- [ ] During the count-in nothing but the click leaves any output
- [ ] Scenario 47 passes
- [ ] A note 50 ms early is on the start

### T11

**Takes in the Project**

- *Issue:* [#486](https://github.com/nickmarrone/evenflow/issues/486)
- *Requirements:* TAKE-1, TAKE-2, TAKE-4, TAKE-5, TAKE-6, TAKE-9, TAKE-11, TAKE-12, REC-11, PRJ-49
- *Blocked by:* T7

`Track` gets rows of `TimelineClip` beside its own, shared in snapshots as those are. *Use* is an edit that joins the rule of what gives way ([TED-4](../m3/03-editing.md)) and the crossfade.

- [ ] A take used whole sounds as the recording did
- [ ] TEST-14's random edits, with takes, find nothing
- [ ] What is in use is right after any of them

### T12

**The loop makes takes**

- *Issue:* [#487](https://github.com/nickmarrone/evenflow/issues/487)
- *Requirements:* REC-22, TAKE-3
- *Blocked by:* T11

- [ ] A hundred passes lie one over the other to the sample
- [ ] Scenario 46 passes in the engine
- [ ] With nothing armed the loop range does nothing, by the test of milestone 3

### T13

**Takes in the window**

- *Issue:* [#488](https://github.com/nickmarrone/evenflow/issues/488)
- *Requirements:* TAKE-7, TAKE-8, TAKE-10, UI-147, UI-148
- *Blocked by:* T8, T12

- [ ] A window test chooses from three takes with the mouse, and with the keys alone
- [ ] *Next take* works while the loop goes round, without a click

### T14

**Record into Slots**

- *Issue:* [#489](https://github.com/nickmarrone/evenflow/issues/489)
- *Requirements:* GRID-72, GRID-73, GRID-74, GRID-75, GRID-77, GRID-78, GRID-79
- *Blocked by:* T8

A recording as one more thing that waits for a boundary, and a clip that plays while its end still comes in. The hard part is that the audio thread plays a clip that the document has not got yet.

- [ ] The loop follows on the sample, at every buffer size and with a round trip of 50 ms
- [ ] Every way to end a recording has a test
- [ ] Undo and redo take the clip away and bring it back

### T15

**Add notes to a clip that plays**

- *Issue:* [#490](https://github.com/nickmarrone/evenflow/issues/490)
- *Requirements:* GRID-76
- *Blocked by:* T14

- [ ] Notes of one pass are heard in the next, on their places
- [ ] A note held across the end of the loop ends there

### T16

**Controllers, live**

- *Issue:* [#491](https://github.com/nickmarrone/evenflow/issues/491)
- *Requirements:* MID-41, MID-42, CV-34
- *Blocked by:* nothing

`Engine::set_pitch_bend()` is there and nothing calls it. The Sandbox's protocol carries notes only; it gets the other messages, and each format's way to take them.

- [ ] The test plugins write down bend, pressure and controllers on their frames
- [ ] The wheel bends a CV voice by the set range
- [ ] The pedal holds a gate

### T17

**Controllers in clips**

- *Issue:* [#492](https://github.com/nickmarrone/evenflow/issues/492)
- *Requirements:* MID-43, MID-44, MID-45, UI-150
- *Blocked by:* T7, T16

- [ ] Scenario 58 passes
- [ ] A recorded curve gives back each step of the controller
- [ ] After a clip stops, no bend and no pedal is left hanging

### T18

**Keep what was played**

- *Issue:* [#493](https://github.com/nickmarrone/evenflow/issues/493)
- *Requirements:* REC-38, REC-39, UI-145
- *Blocked by:* T11, T14

The store of T5 goes round and keeps its last minutes.

- [ ] Scenario 49 passes
- [ ] The memory is that which the settings say, and is given back on disarming

### T19

**Playing live is not held back**

- *Issue:* [#494](https://github.com/nickmarrone/evenflow/issues/494)
- *Requirements:* LAT-8, REC-13
- *Blocked by:* T6

In `render_graph.cpp`, the delay of a track that is monitored moves ahead of its chain. Go through the design with the user first: it touches how every track is lined up.

- [ ] With 2000 samples of latency elsewhere, a live note comes out as early as without
- [ ] The track's clips are still in time with the others
- [ ] Projects without a monitored input render the same samples as before

### T20

**Outboards**

- *Issue:* [#495](https://github.com/nickmarrone/evenflow/issues/495)
- *Requirements:* LAT-9, LAT-10, LAT-11, SYNC-16
- *Blocked by:* T19

Outputs that leave early. `set_midi_outputs()` has a negative offset for which the mix waits; the same for CV and audio outputs, by the round trip.

- [ ] Scenario 54 passes
- [ ] Without a track that hears it, an Outboard changes nothing
- [ ] An output in no Outboard is as late as before

### T21

**Main as an input, and unused files**

- *Issue:* [#496](https://github.com/nickmarrone/evenflow/issues/496)
- *Requirements:* TRK-33, PRJ-51
- *Blocked by:* T6

- [ ] A minute of Main recorded is what went to the speakers, without the metronome
- [ ] A file that undo, a take or the recovery copy still needs is never offered

### T22

**Long files play from the disk**

- *Issue:* [#497](https://github.com/nickmarrone/evenflow/issues/497)
- *Requirements:* DSK-1, DSK-2, DSK-3, DSK-4, DSK-5, DSK-6, DSK-7, DSK-8, TLN-13, PRJ-52, PRJ-53
- *Blocked by:* T5

`AudioData` becomes something that can have a part in memory and fetch the rest. What gets clips ready before a start, a jump or a loop already knows what is coming; it now asks for the sound too. May be split into Timeline and Slots.

- [ ] Scenario 52 passes, bit for bit
- [ ] A disk that is too slow silences one clip and nothing else
- [ ] A launch of a long clip starts on its sample

### T23

**Settings for inputs and files**

- *Issue:* [#498](https://github.com/nickmarrone/evenflow/issues/498)
- *Requirements:* UI-152
- *Blocked by:* T2, T4, T18, T20, T22

- [ ] A window test measures through the loopback, makes an Outboard and hears it

### T24

**Find transients**

- *Issue:* [#499](https://github.com/nickmarrone/evenflow/issues/499)
- *Requirements:* AUD-51, AUD-52, AUD-53, TEST-21
- *Blocked by:* nothing

From the public literature on onset detection, in the engine, beside the waveform overview and cached with it.

- [ ] The numbers of AUD-52 hold on the test set, on every platform the same

### T25

**Find the tempo**

- *Issue:* [#500](https://github.com/nickmarrone/evenflow/issues/500)
- *Requirements:* AUD-54, AUD-55, AUD-56, AUD-57, AUD-58
- *Blocked by:* T24

- [ ] The numbers of AUD-55 hold on the test set
- [ ] An existing Project opens with the tempos it had
- [ ] A drummer from 118 to 124 BPM is followed within 10 ms a bar

### T26

**Anchors on transients, and Quantize**

- *Issue:* [#501](https://github.com/nickmarrone/evenflow/issues/501)
- *Requirements:* AUD-59, AUD-60, UI-149
- *Blocked by:* T2, T25

- [ ] Scenario 53 passes up to Slices
- [ ] *Quantize* at 0 % changes nothing, and at 100 % puts each hit within 5 ms

### T27

**Slices**

- *Issue:* [#502](https://github.com/nickmarrone/evenflow/issues/502)
- *Requirements:* AUD-61, AUD-62, AUD-63, AUD-64, AUD-65, AUD-66, TEST-25
- *Blocked by:* T1, T24

One more mode behind the interface of [ADR 0009](../../adr/0009-stretch-behind-one-interface.md).

- [ ] At its own tempo the clip is its file, bit for bit
- [ ] Each slice starts on its sample at every buffer size, through a ramp
- [ ] The user has listened

### T28

**The final names of the modes**

- *Issue:* [#503](https://github.com/nickmarrone/evenflow/issues/503)
- *Requirements:* AUD-67
- *Blocked by:* T27

The window, the manual, the specs and the glossary. The words in `project.json` stay.

- [ ] No old name is left where a user reads it

### T29

**Hardware Instrument**

- *Issue:* [#504](https://github.com/nickmarrone/evenflow/issues/504)
- *Requirements:* HWD-1, HWD-2, HWD-3, HWD-7, HWD-8, HWD-9, HWD-10, HWD-11, HWD-12
- *Blocked by:* T16, T20

A Device that sends early and reports its round trip as latency.

- [ ] Through the loopback its sound is on the sample, with *Time* measured
- [ ] A missing port or input is told, kept and used again when it is back

### T30

**Hardware Effect**

- *Issue:* [#505](https://github.com/nickmarrone/evenflow/issues/505)
- *Requirements:* HWD-4, HWD-5, HWD-6, UI-151
- *Blocked by:* T2, T29

With the cards of both. The tuner's window, also in UI-151, comes with T34.

- [ ] Scenario 55 passes
- [ ] At *Mix* 50 % a cable gives the input back without a comb
- [ ] An output in use elsewhere cannot be chosen

### T31

**Export in real time**

- *Issue:* [#506](https://github.com/nickmarrone/evenflow/issues/506)
- *Requirements:* EXP-17, EXP-18, EXP-19, EXP-20, EXP-21
- *Blocked by:* T29, T30

The export runs on the device rather than off it, through the recorder of T5.

- [ ] Scenario 56 passes
- [ ] Without hardware nothing changes in an export, bytes included

### T32

**Pitch tables**

- *Issue:* [#507](https://github.com/nickmarrone/evenflow/issues/507)
- *Requirements:* TUN-8, TUN-10, CV-35
- *Blocked by:* nothing

- [ ] A glide through a table is within 1 cent of the simulated oscillator's truth
- [ ] A table that is missing is told, and the voice plays at 1 V per octave

### T33

**Hear a pitch, and make the table**

- *Issue:* [#508](https://github.com/nickmarrone/evenflow/issues/508)
- *Requirements:* TUN-3, TUN-4, TUN-5, TUN-6, TUN-9, TUN-12, TUN-13, TEST-22
- *Blocked by:* T4, T32

- [ ] Scenario 57 passes, in the loopback and in VCV Rack
- [ ] Sine, saw, a narrow pulse and noise beneath them are told within 0.2 cents
- [ ] Each failure of TUN-12 has a test

### T34

**The tuner in the window**

- *Issue:* [#509](https://github.com/nickmarrone/evenflow/issues/509)
- *Requirements:* TUN-1, TUN-2, TUN-7, TUN-11
- *Blocked by:* T2, T33

- [ ] A window test tunes a voice with Space alone
- [ ] The user has tuned an oscillator

### T35

**The CV graph**

- *Issue:* [#526](https://github.com/nickmarrone/evenflow/issues/526)
- *Requirements:* TOOL-2, TOOL-4, TOOL-5, TOOL-38, TOOL-39, TOOL-42, TOOL-43
- *Blocked by:* nothing

Modules with ports, cables, volts, points every 16 frames with jumps between, the order of it all, and loops. A part of the engine by itself, with nothing connected to it yet. Its design is in ADR [0024](../../adr/0024-cv-in-volts-at-points.md); it makes no concession to the modulation there is, which it will replace.

- [ ] An octave is 1 V at the end of any chain, within a tenth of a cent
- [ ] The points and jumps lie on the same frames of the song at every buffer size
- [ ] A chain of modules adds no delay; a loop is one point late where it closes, and nothing else is
- [ ] An edit while it runs is heard without a jump
- [ ] A new module needs no change to the graph

### T52

**All modulation runs in the CV graph**

- *Issue:* [#527](https://github.com/nickmarrone/evenflow/issues/527)
- *Requirements:* TOOL-1, TOOL-6, TOOL-7, TOOL-40, TOOL-44, TOOL-45
- *Blocked by:* T35

LFO, envelope, follower, step sequencer, random, Clip Modulation, Macros and automation become modules or inputs of the graph, and move the controls through it. `DestinationValues` and the Modulators of the Project go, and the Project file has modules, ports and cables. No Project of before has to open.

- [ ] Nothing of the old way is left
- [ ] Every requirement of modulation in the spec has a test that passes; where the spec of CV says something new, the test does too
- [ ] The Project keeps its limit of CV
- [ ] A mapping with *1 V/oct* moves a cutoff by an octave for each volt
- [ ] A Project with much automation takes less of a processor than before, measured

### T53

**Attenuverter**

- *Issue:* [#528](https://github.com/nickmarrone/evenflow/issues/528)
- *Requirements:* TOOL-8, TOOL-9
- *Blocked by:* T52

The first of the new modules, and the proof that adding one is easy.

- [ ] Every output is tested against a table of inputs
- [ ] A chain of three modules reaches a Hardware CV out on the same sample as what feeds it

### T49

**Triggers are gates in cables**

- *Issue:* [#529](https://github.com/nickmarrone/evenflow/issues/529)
- *Requirements:* TOOL-3, TOOL-47
- *Blocked by:* T52

Notes, launches and the transport are modules with gate outputs, and what starts a module is a gate that is patched to it. The trigger setting goes. Most modules need a gate.

- [ ] An LFO starts an envelope, on the frame
- [ ] A new envelope on a MIDI Track is patched to its notes
- [ ] A gate struck again while it is on starts an envelope anew

### T50

**Notes and CV meet**

- *Issue:* [#530](https://github.com/nickmarrone/evenflow/issues/530)
- *Requirements:* TOOL-48, TOOL-49, TOOL-50, TOOL-51, TOOL-52, TOOL-53, TOOL-54
- *Blocked by:* T49

Two kinds of cable, and two modules that agree on which one goes between them. What takes notes also takes pitch, gate and velocity as CV.

- [ ] Pitch and gate played into a synth as CV give the notes they were made from, on their frames
- [ ] Notes made from CV are recorded into a clip
- [ ] A chord goes through a notes cable as a chord
- [ ] A cable carries the same after the Project was saved and opened

### T36

**VCA, Mixer, Rectifier, Logic and Compare**

- *Issue:* [#531](https://github.com/nickmarrone/evenflow/issues/531)
- *Requirements:* TOOL-10, TOOL-13, TOOL-14, TOOL-15, TOOL-36, TOOL-37
- *Blocked by:* T49

- [ ] Every output of each is tested against a table of inputs

### T37

**Noise, Hold, Slew and Quantizer**

- *Issue:* [#532](https://github.com/nickmarrone/evenflow/issues/532)
- *Requirements:* TOOL-11, TOOL-12, TOOL-19, TOOL-20, TOOL-60
- *Blocked by:* T49, T50

With these and a synth there are random notes in a scale.

- [ ] A held value is the one on the sample of the gate, at every buffer size
- [ ] Noise through Hold and the Quantizer plays notes of the scale only, the same each time
- [ ] The Quantizer sends a chord on as a chord

### T38

**Bernoulli Gate and Div / Mult**

- *Issue:* [#533](https://github.com/nickmarrone/evenflow/issues/533)
- *Requirements:* TOOL-16, TOOL-17, TOOL-18
- *Blocked by:* T49

- [ ] Over 10,000 gates each output of the Bernoulli Gate is chosen as often as its weight says, within 2 %, and the same each time

### T39

**Keyframes**

- *Issue:* [#534](https://github.com/nickmarrone/evenflow/issues/534)
- *Requirements:* TOOL-21, TOOL-22, TOOL-23, TOOL-24, TOOL-25
- *Blocked by:* T49

- [ ] Sixteen channels move over keyframes without a jump, except where *step* is chosen

### T40

**Segments**

- *Issue:* [#535](https://github.com/nickmarrone/evenflow/issues/535)
- *Requirements:* TOOL-26, TOOL-27, TOOL-28, TOOL-29, TOOL-30, TOOL-31
- *Blocked by:* T49

- [ ] One module is, by its settings alone, an envelope, an LFO and a step sequencer
- [ ] Segments are added and removed while it runs, without a jump

### T51

**Gate sequencer**

- *Issue:* [#536](https://github.com/nickmarrone/evenflow/issues/536)
- *Requirements:* TOOL-55, TOOL-56, TOOL-57, TOOL-58, TOOL-59
- *Blocked by:* T49, T50

And a gate output for the step sequencer there is.

- [ ] Each gate begins and ends on its frame, at every buffer size, also when a clock from outside moves it on
- [ ] A gate of 0 % is a trigger of the set length, and tied steps have no gap

### T44

**The CV modules are fast enough**

- *Issue:* [#537](https://github.com/nickmarrone/evenflow/issues/537)
- *Requirements:* PERF-20
- *Blocked by:* T36, T37, T38, T39, T40, T51

- [ ] The target is met on the development machine, over several runs

### T54

**Draw the CV tab**

- *Issue:* [#538](https://github.com/nickmarrone/evenflow/issues/538)
- *Blocked by:* nothing

The tab beside the Chain with its modules and cables, a card for each module, how CV, gates and notes look apart, and the names. On the 13" MacBook too.

- [x] The user has approved the drawings (2026-12-25)

### T56

**The CV level card, and CV by its name**

- *Issue:* [#539](https://github.com/nickmarrone/evenflow/issues/539)
- *Requirements:* TOOL-34, TOOL-46
- *Blocked by:* T52, T54

Strength and *Invert* on the card of a CV level; and the window says *CV*, *Hardware CV out* and *Hardware CV in*, with the manual.

- [x] No text of the window says *Source* or *CV output* any more, by a test over its texts
- [x] An output patched to a Hardware CV out has its voltage exactly
- [x] The limit of CV ([TOOL-42](11-cv-tools.md)) is set with the Project's settings

### T41

**The CV tab**

- *Issue:* [#540](https://github.com/nickmarrone/evenflow/issues/540)
- *Requirements:* TOOL-32, TOOL-33, TOOL-41
- *Blocked by:* T54, T56, T36, T37, T38

Modules as cards that the user places freely, with cables between them.

- [x] A window test patches three modules with cables, and one without the mouse
- [x] A window test makes random notes on a synth: Noise, Hold and Quantizer

### T55

**Cards for Keyframes, Segments and the Gate sequencer**

- *Issue:* [#541](https://github.com/nickmarrone/evenflow/issues/541)
- *Requirements:* TOOL-35
- *Blocked by:* T41, T39, T40, T51

- [x] A window test draws a curve, a keyframe and a row of gates; one stroke is one undo step

### T57

**Scope: see CV over time**

- *Issue:* [#547](https://github.com/nickmarrone/evenflow/issues/547)
- *Requirements:* TOOL-61, TOOL-62, TOOL-63, TOOL-64, TOOL-65
- *Blocked by:* T52, T54

- [x] A gate's edge is shown on its own sample, and every jump is seen, however short
- [x] What is shown is what the graph puts out, across an edit and at several buffer sizes
- [x] Nothing on the audio thread waits for the window
- [x] A window test shows an LFO and a gate, and reads a voltage with *Hold*

### T42

**Hardware CV in**

- *Issue:* [#542](https://github.com/nickmarrone/evenflow/issues/542)
- *Requirements:* CV-36, CV-37, CV-38, CV-39, CV-40
- *Blocked by:* T3, T49

The line inputs of the UltraLite mk3 pass changes only, so gates and triggers can be tried on it, and steady voltages with VCV Rack.

- [ ] Through the loopback, a voltage comes back within 0.1 % of the span
- [ ] Pitch and gate from VCV Rack play a synth
- [ ] The user has tried *Test* on their interface

### T43

**Evenflow follows a clock from the modular**

- *Issue:* [#543](https://github.com/nickmarrone/evenflow/issues/543)
- *Requirements:* SYNC-17, SYNC-18
- *Blocked by:* T42

- [ ] A clock with 1 ms of jitter is followed as steadily as MIDI clock

### T45

**Perform, Lock, Patch view and Find**

- *Issue:* [#511](https://github.com/nickmarrone/evenflow/issues/511)
- *Requirements:* UI-153, UI-154, UI-155
- *Blocked by:* T13, T14, T18, T30, T41

- [ ] With Lock on, only a Slot of an armed track can be filled, by a test over the list of controls

### T46

**Everything from the keyboard**

- *Issue:* [#512](https://github.com/nickmarrone/evenflow/issues/512)
- *Requirements:* UI-156, UI-157, TEST-23
- *Blocked by:* T15, T17, T21, T23, T26, T31, T34, T41, T42, T45

Keys and names. Each window ticket brings its own; this one closes the gaps.

- [ ] A window test records, chooses a take and loops a Slot without the mouse

### T47

**Performance**

- *Issue:* [#513](https://github.com/nickmarrone/evenflow/issues/513)
- *Requirements:* PERF-14, PERF-15, PERF-16, PERF-17, PERF-18, PERF-19
- *Blocked by:* T12, T22, T25, T27

Benchmarks beside those there are.

- [ ] All targets are met on the development machine, over several runs

### T48

**Acceptance and the manual**

- *Issue:* [#514](https://github.com/nickmarrone/evenflow/issues/514)
- *Requirements:* PRJ-48, TEST-24, scenarios 44 to 63
- *Blocked by:* all others

The scenarios as tests, the hardware check, the manual, and `PRODUCT.md`.

- [ ] No row of the coverage list says *Not built yet*
- [ ] The user has recorded an evening with the modular
