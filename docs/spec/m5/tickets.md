# Tickets for milestone 5

A split into pull requests, in the order to do them. Each names its issue. The user settled the [open points](open-points.md) on 2026-12-31.

Useful early: after T5 and T7 pads launch Slots and knobs move filters, after T11 songs have places, after T12 notes can be quantized, after T17 there are grooves, after T21 the seven effects, after T25 the MIDI effects. After T28 tracks can be frozen and bounced, and after T32 sounds are found in the browser. The groups T2 to T7, T8 to T10, T12 to T18, T19 to T22, T23 to T26, T27 to T29, T30 to T33, and T11, T34, T35, T37 and T38 can be moved against each other.

Tempo sync gets an ADR (T37), and so does the way the expression of single notes is kept (T35). Every ticket puts its tests into [coverage.md](coverage.md) in place of *Not built yet*.

### T1

**Drawings of the browser, controllers, note tools and frozen tracks**

- *Issue:* [#572](https://github.com/nickmarrone/evenflow/issues/572)
- *Requirements:* none of its own
- *Blocked by:* nothing
- *Settled by:* [Q3](open-points.md#q3), [Q9](open-points.md#q9), [Q10](open-points.md#q10)

Drawings in the design's file and with its scripts, as for recording: the browser, *Map controllers* and the list of mappings, *Cue* and the crossfader, the tools and lanes of the note editor, the cards of the MIDI effects and the panels of the seven effects, frozen tracks, places and tempo sync, in both layouts and at 1280 × 720. The user approves them before anything of them is built.

- [ ] Every control of [the window's file](10-window.md) has a place
- [ ] The check of contrast and sizes passes, and all states differ in grey
- [ ] The user has approved them

### T2

**A knob moves a parameter**

- *Issue:* [#573](https://github.com/nickmarrone/evenflow/issues/573)
- *Requirements:* MAP-1, MAP-2, MAP-4, MAP-5, MAP-10, TEST-26
- *Blocked by:* nothing
- *Settled by:* [Q1](open-points.md#q1)

The engine's part and the document: mappings, the *Remote* switch, and what a hand on a control does today, done by a message. With the virtual controller for the tests.

- [ ] A mapped knob takes over from a lane, is recorded, and is released
- [ ] A mapped message does not reach the tracks
- [ ] RealtimeSanitizer is content

### T3

**Pick-up, and knobs without ends**

- *Issue:* [#574](https://github.com/nickmarrone/evenflow/issues/574)
- *Requirements:* MAP-6, MAP-7, MAP-8
- *Blocked by:* T2
- *Settled by:* [Q2](open-points.md#q2)

All three modes, 14 bits, and the codings of steps.

- [ ] No mode but *Jump* ever makes a jump, by a test over random turns
- [ ] Each coding is found from its first turns

### T4

**Buttons, pedals and commands**

- *Issue:* [#575](https://github.com/nickmarrone/evenflow/issues/575)
- *Requirements:* MAP-9
- *Blocked by:* T2
- *Settled by:* [Q1](open-points.md#q1)

One table of commands serves the keys and the controllers.

- [ ] Every command that has a key can be mapped, by a test over the list
- [ ] A pedal starts and ends a recording

### T5

**Slots and Scenes from pads**

- *Issue:* [#576](https://github.com/nickmarrone/evenflow/issues/576)
- *Requirements:* GRID-80, GRID-81, GRID-82
- *Blocked by:* T2

Pads as a Slot's own launch control, blocks of them, and velocity to volume.

- [ ] *Gate*, *Toggle* and *Repeat* work from a pad on the sample
- [ ] Velocity turns down audio and notes as the spec says

### T6

**Answers to the controller**

- *Issue:* [#577](https://github.com/nickmarrone/evenflow/issues/577)
- *Requirements:* MAP-13, MAP-14
- *Blocked by:* T3, T5
- *Settled by:* [Q3](open-points.md#q3)

Values sent back, limited in rate, and all of them when a port appears.

- [ ] The virtual controller sees every state of a Slot
- [ ] A knob that is turned gets no answer

### T7

**Map controllers in the window**

- *Issue:* [#578](https://github.com/nickmarrone/evenflow/issues/578)
- *Requirements:* MAP-3, MAP-11, MAP-12, UI-158, UI-159
- *Blocked by:* T1, T3, T4, T5

The switch, the tint, the list, and where a waiting knob stands.

- [ ] A window test maps a knob and a pad, changes a range and removes a mapping, without the mouse too

### T8

**The cue output**

- *Issue:* [#579](https://github.com/nickmarrone/evenflow/issues/579)
- *Requirements:* CUE-1, CUE-2, CUE-3, CUE-4
- *Blocked by:* nothing
- *Settled by:* [Q10](open-points.md#q10)

A second mix in the graph, beside Main's.

- [ ] Main is the same bit for bit with *Cue* on
- [ ] The cue is in time within one sample behind latent plugins

### T9

**The crossfader**

- *Issue:* [#580](https://github.com/nickmarrone/evenflow/issues/580)
- *Requirements:* XFD-1, XFD-2, XFD-3
- *Blocked by:* nothing
- *Settled by:* [Q10](open-points.md#q10)

Beside the strip's volume in the graph, and a Destination.

- [ ] Each curve is right at five places
- [ ] With no track on a side the graph is as before

### T10

**Cue and crossfader in the window**

- *Issue:* [#581](https://github.com/nickmarrone/evenflow/issues/581)
- *Requirements:* UI-160
- *Blocked by:* T1, T8, T9

In the strips and at Main, in both layouts.

- [ ] A window test cues a track and moves the crossfader without the mouse

### T11

**Places on the Timeline**

- *Issue:* [#582](https://github.com/nickmarrone/evenflow/issues/582)
- *Requirements:* TLN-14, TLN-15, TLN-16, TLN-17
- *Blocked by:* nothing

The document, jumping on a boundary, and export for each stretch. With plain flags on the ruler, so that it can be used at once.

- [ ] A jump while playing is on the sample of the boundary
- [ ] Time that is inserted or removed moves places
- [ ] Each stretch gets its file

### T12

**Quantize, humanize, split and join**

- *Issue:* [#583](https://github.com/nickmarrone/evenflow/issues/583)
- *Requirements:* NOTE-1, NOTE-2, NOTE-3, NOTE-4
- *Blocked by:* nothing

In the engine, as edits of a clip, with commands in the menu of the note editor.

- [ ] Each tool is one undo step and keeps notes of one pitch apart
- [ ] Strength and swing are right to the tick

### T13

**Scales, folding and transforms**

- *Issue:* [#584](https://github.com/nickmarrone/evenflow/issues/584)
- *Requirements:* NOTE-5, NOTE-8, NOTE-9
- *Blocked by:* T12

The scales in one table that the MIDI effects use too.

- [ ] Turning upside down or reversing twice gives the clip back
- [ ] *Fit to scale* leaves no note beside the scale

### T14

**Chance, repeats and chance groups**

- *Issue:* [#585](https://github.com/nickmarrone/evenflow/issues/585)
- *Requirements:* NOTE-6, NOTE-7
- *Blocked by:* nothing

Drawn as Next Actions are, so the same way of playing gives the same notes.

- [ ] 10 000 passes have the shares that are set, within 2 %
- [ ] Export and playing give the same notes

### T15

**Make notes**

- *Issue:* [#586](https://github.com/nickmarrone/evenflow/issues/586)
- *Requirements:* NOTE-10
- *Blocked by:* T13

*Rhythm*, *Line* and *Chords*, as ordinary notes.

- [ ] What is made lies in the selection and in the scale

### T16

**The note editor's new tools in the window**

- *Issue:* [#587](https://github.com/nickmarrone/evenflow/issues/587)
- *Requirements:* NOTE-11, UI-161
- *Blocked by:* T1, T13, T14, T15

*Tools*, *Scale*, *Fold*, the signs in the notes, the lane, and several clips at once.

- [ ] A window test quantizes, folds and sets a chance without the mouse

### T17

**Grooves**

- *Issue:* [#588](https://github.com/nickmarrone/evenflow/issues/588)
- *Requirements:* GRV-1, GRV-2, GRV-3, GRV-4, GRV-5, GRV-6, GRV-7
- *Blocked by:* T12
- *Settled by:* [Q4](open-points.md#q4)

Taken from a clip, applied while it plays, written on request.

- [ ] A groove taken from a clip and put on the straight one gives the first back, within a tick
- [ ] In Slices the cuts move, and nothing is heard twice

### T18

**Grooves in the window**

- *Issue:* [#589](https://github.com/nickmarrone/evenflow/issues/589)
- *Requirements:* none of its own
- *Blocked by:* T1, T17

The *Groove* part of the Clip tab ([UI-161](10-window.md)), with outlines where notes are heard.

- [ ] A window test takes a groove and puts it on another clip

### T19

**The seven effects: shared parts, limiter and gate**

- *Issue:* [#590](https://github.com/nickmarrone/evenflow/issues/590)
- *Requirements:* FX-10, LIM-1, LIM-2, LIM-3, GAT-1, GAT-2, GAT-3, TEST-27
- *Blocked by:* nothing

The LFO of the filter moves out so that others can use it; then the limiter and the gate, with plain panels.

- [ ] No sample of any test signal is above the ceiling
- [ ] Between samples it holds within 0.1 dB, against a reference at 16 times the rate

### T20

**Saturator and distortion**

- *Issue:* [#591](https://github.com/nickmarrone/evenflow/issues/591)
- *Requirements:* FX-9, SAT-1, SAT-2, DST-1, DST-2, DST-3
- *Blocked by:* nothing

With the oversampling of the filter's drive made fit for two, four and eight times.

- [ ] Aliasing is as FX-9 says at 44.1, 48 and 96 kHz
- [ ] Neutral is bit for bit

### T21

**Chorus, phaser and flanger**

- *Issue:* [#592](https://github.com/nickmarrone/evenflow/issues/592)
- *Requirements:* CHO-1, PHA-1, PHA-2, FLA-1, FLA-2
- *Blocked by:* T19

Three on the shared LFO.

- [ ] Notches lie where they belong
- [ ] Synced, an export and playing from the middle agree

### T22

**The panels of the seven effects**

- *Issue:* [#593](https://github.com/nickmarrone/evenflow/issues/593)
- *Requirements:* UI-163
- *Blocked by:* T1, T19, T20, T21

Pictures as [FX-8](../m2/06-effects.md) asks for.

- [ ] Each picture agrees with the sound measured, as for the effects before

### T23

**A place for MIDI effects, and Note length**

- *Issue:* [#594](https://github.com/nickmarrone/evenflow/issues/594)
- *Requirements:* MFX-1, MFX-2, MFX-3, MFX-4, MFX-5, MFX-6, LEN-1
- *Blocked by:* nothing

The chain before the Instrument, on tracks and in Layers, with one effect to try it.

- [ ] A random run of locates, loops, stops and switches leaves no note hanging
- [ ] *Notes to clip* gives what was heard
- [ ] RealtimeSanitizer is content

### T24

**Arpeggiator**

- *Issue:* [#595](https://github.com/nickmarrone/evenflow/issues/595)
- *Requirements:* ARP-1, ARP-2, ARP-3, ARP-4
- *Blocked by:* T23

One more Device on the place for MIDI effects.

- [ ] Every order and rate is tested against a list of notes, through a tempo ramp

### T25

**Chord, Scale, Random and Velocity**

- *Issue:* [#596](https://github.com/nickmarrone/evenflow/issues/596)
- *Requirements:* CHD-1, SCA-1, NRN-1, NRN-2
- *Blocked by:* T13, T23

With the table of scales from the note editor.

- [ ] Each is tested against a list of notes
- [ ] A pitch made twice sounds once and ends once

### T26

**The cards of the MIDI effects**

- *Issue:* [#597](https://github.com/nickmarrone/evenflow/issues/597)
- *Requirements:* UI-162
- *Blocked by:* T1, T24, T25

With the pattern, and the notes in and out.

- [ ] A window test writes a pattern without the mouse

### T27

**Freeze and unfreeze**

- *Issue:* [#598](https://github.com/nickmarrone/evenflow/issues/598)
- *Requirements:* FRZ-1, FRZ-2, FRZ-3, FRZ-4, FRZ-5, FRZ-6, FRZ-7, FRZ-8, FRZ-9
- *Blocked by:* nothing
- *Settled by:* [Q8](open-points.md#q8)

The export's own engine renders it in the background.

- [ ] A frozen track nulls against itself below −90 dB, launched, looped and located
- [ ] No plugin of it runs
- [ ] Unfrozen, the document is as before, byte for byte

### T28

**Bounce**

- *Issue:* [#599](https://github.com/nickmarrone/evenflow/issues/599)
- *Requirements:* BNC-1, BNC-2, BNC-3, BNC-4
- *Blocked by:* T27

On the rendering of freezing, with Anchors as *Consolidate* sets them.

- [ ] It equals the export of the track before dither
- [ ] The loop of a Slot has no seam

### T29

**Freeze and bounce in the window**

- *Issue:* [#600](https://github.com/nickmarrone/evenflow/issues/600)
- *Requirements:* UI-164
- *Blocked by:* T1, T27, T28

Menus, progress, the look of a frozen track.

- [ ] A window test freezes a Group and unfreezes one track of it

### T30

**What the browser knows**

- *Issue:* [#601](https://github.com/nickmarrone/evenflow/issues/601)
- *Requirements:* BRW-2, BRW-3, BRW-4, BRW-5, BRW-11
- *Blocked by:* nothing

The index, the search and tags, without a window.

- [ ] 100 000 files are searched within 100 ms
- [ ] A folder that does not answer holds nothing up

### T31

**Presets of the plugin formats**

- *Issue:* [#602](https://github.com/nickmarrone/evenflow/issues/602)
- *Requirements:* BRW-9
- *Blocked by:* T30

`.vstpreset` files and the preset discovery of CLAP, read in the scanner's processes.

- [ ] A test plugin of each format offers presets that load
- [ ] One that crashes while it is asked is named, and the rest are there

### T32

**The browser in the window**

- *Issue:* [#603](https://github.com/nickmarrone/evenflow/issues/603)
- *Requirements:* BRW-1, BRW-6, BRW-7, BRW-10, UI-165
- *Blocked by:* T1, T30, T31
- *Settled by:* [Q9](open-points.md#q9)

The panel, dragging out of it, and *Swap*.

- [ ] A window test finds a loop and puts it into a Slot without the mouse

### T33

**Preview**

- *Issue:* [#604](https://github.com/nickmarrone/evenflow/issues/604)
- *Requirements:* BRW-8
- *Blocked by:* T8, T32

On the cue output or Main, in time.

- [ ] The preview starts on the beat
- [ ] It is in no recording and no export

### T34

**Tunings**

- *Issue:* [#605](https://github.com/nickmarrone/evenflow/issues/605)
- *Requirements:* SCL-1, SCL-2, SCL-3, SCL-4, SCL-5, SCL-6, SCL-7, SCL-8
- *Blocked by:* nothing
- *Settled by:* [Q5](open-points.md#q5)

Reading the two kinds of file, voltages, and the three ways to reach plugins. The choice in the window is a plain list.

- [ ] The voltages are right within 0.1 cent
- [ ] The recorder plugins get the tuning in both formats
- [ ] Without a tuning nothing changes, bit for bit

### T35

**MPE comes in, is played and recorded**

- *Issue:* [#606](https://github.com/nickmarrone/evenflow/issues/606)
- *Requirements:* MPE-1, MPE-2, MPE-3, MPE-5, MPE-6, MPE-8, TEST-28
- *Blocked by:* nothing
- *Settled by:* [Q6](open-points.md#q6)

Zones, curves of single notes in the document, and both plugin formats.

- [ ] What the virtual controller plays arrives at each plugin note by note, live and from the clip
- [ ] An ordinary keyboard's own pressure for each key works

### T36

**Expression in the editor, on the modular and outward**

- *Issue:* [#607](https://github.com/nickmarrone/evenflow/issues/607)
- *Requirements:* MPE-4, MPE-7, MPE-9
- *Blocked by:* T16, T35
- *Settled by:* [Q6](open-points.md#q6)

Drawing the curves, CV of each voice, and MPE to a MIDI output.

- [ ] Through the loopback each of four voices has its own bend within 1 cent
- [ ] A window test bends one note of a chord

### T37

**Tempo sync over the network**

- *Issue:* [#608](https://github.com/nickmarrone/evenflow/issues/608)
- *Requirements:* SYNC-19, SYNC-20, SYNC-21, SYNC-22, SYNC-23, TEST-29, UI-167
- *Blocked by:* nothing
- *Settled by:* [Q7](open-points.md#q7)

The library as a submodule with its row in the notices, an ADR, and the transport led as by a MIDI clock.

- [ ] Two Evenflows stay within 1 ms for ten minutes
- [ ] The licence of the library and what it needs is checked and noted

### T38

**Recording voltages, and modules for each voice**

- *Issue:* [#609](https://github.com/nickmarrone/evenflow/issues/609)
- *Requirements:* REC-40, REC-41, REC-42, TOOL-73, TOOL-74, TOOL-75
- *Blocked by:* nothing

The recorder takes CV beside sound and notes, and every CV module gets copies as the LFO has them.

- [ ] A recorded lane moves its Destination as the module did, within 0.1 %
- [ ] A patch per voice gives each note its own
- [ ] No memory is taken on the audio thread

### T39

**Perform, Lock, Patch view, Find and the keyboard**

- *Issue:* [#610](https://github.com/nickmarrone/evenflow/issues/610)
- *Requirements:* UI-166, UI-168, UI-169, UI-170, TEST-30
- *Blocked by:* T7, T10, T11, T18, T22, T26, T29, T33, T36, T37, T38

Each window ticket brings its own keys and names; this one closes the gaps.

- [ ] With *Lock* on, a test over the list of controls changes nothing it should not
- [ ] Every control has its row in the window tests

### T40

**Performance**

- *Issue:* [#611](https://github.com/nickmarrone/evenflow/issues/611)
- *Requirements:* PERF-21, PERF-22, PERF-23, PERF-24, PERF-25, PERF-26
- *Blocked by:* T6, T17, T21, T25, T27, T30, T36, T37, T38

Benchmarks beside those there are.

- [ ] All targets are met on the development machine, over several runs

### T41

**Acceptance and the manual**

- *Issue:* [#612](https://github.com/nickmarrone/evenflow/issues/612)
- *Requirements:* PRJ-54, PRJ-55, PRJ-56, TEST-31, scenarios 64 to 80
- *Blocked by:* all others

The scenarios as tests, the hardware and listening checks, the manual, and `PRODUCT.md`.

- [ ] No row of the coverage list says *Not built yet*
- [ ] The user has played a set with a controller and the modular

### T42

**The Classic Filter**

- *Issue:* [#648](https://github.com/nickmarrone/evenflow/issues/648)
- *Requirements:* CLF-1 to CLF-20, PERF-27, TEST-32
- *Blocked by:* nothing

Added on 2027-01-01, and done before T41. In two pull requests: what all share with the first six characters, then the other four.

- [ ] The regular filter sounds as before, to the bit
- [ ] Each character meets its row and its rules, in tests without a window
- [ ] The user has listened to each

### T43

**The Multiband Compressor**

- *Issue:* [#651](https://github.com/nickmarrone/evenflow/issues/651)
- *Requirements:* MBC-1 to MBC-17, PERF-28, TEST-33
- *Blocked by:* nothing

Added on 2027-01-02, and done before T41. The sound first, tested without a window; then the panel, after the user has seen a drawing of it.

- [ ] The regular compressor sounds as before, to the bit
- [ ] With nothing turned up or down the bands add up to the level of the input
- [ ] The user has listened to it

### T44

**The Classic Compressor**

- *Issue:* [#652](https://github.com/nickmarrone/evenflow/issues/652)
- *Requirements:* CLC-1 to CLC-19, PERF-29, TEST-34
- *Blocked by:* nothing

Added on 2027-01-02, and done before T41. In two pull requests: what all share with *Punch*, *Smooth*, *Bus* and *Knock*, then the other three.

- [ ] The regular compressor sounds as before, to the bit
- [ ] Each character meets its row and its rules, in tests without a window
- [ ] The user has listened to each
