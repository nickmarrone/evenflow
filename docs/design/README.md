# Design of the main window

**Status:** agreed as a direction on 2026-12-15, reviewed and decided further on 2026-12-22. The user approved the drawings on 2026-12-22 ([#358](https://github.com/nickmarrone/evenflow/issues/358)). It is built ([#360](https://github.com/nickmarrone/evenflow/issues/360) to [#376](https://github.com/nickmarrone/evenflow/issues/376)); [the manual](../manual/README.md) has pictures of the window itself, and [Where the window differs](#where-the-window-differs) says what is not as drawn. This is a design, not the spec: code is written from [docs/spec/](../spec/look/01-window.md). [PRODUCT.md](../../PRODUCT.md) says who it is for.

`main-window.figcraft` holds all the drawings and opens in FigCraft. The pictures are exported from it.

## The frame (#355)

| Picture | Shows |
| --- | --- |
| [1](frame-1-build-1440x800.png) | Build on a 13-inch laptop |
| [2](frame-2-perform-1440x800.png) | Perform on a 13-inch laptop |
| [3](frame-3-forty-tracks-1440x800.png) | 40 tracks, 8 of them Groups, and 6 Returns, on the same laptop |
| [4](frame-4-empty-project-1440x800.png) | An empty Project, with the left panel opened by hand |
| [5](frame-5-large-screen-2560x1440.png) | The 40 tracks on a large screen, with every row of the strips |
| [6](frame-6-perform-large-screen-1920x1080.png) | Perform on a desk's screen |
| [7](frame-7-smallest-1280x720.png) | The smallest window |
| [8](frame-8-room-for-later-1920x1080.png) | Room for what is not built yet: the Timeline, the record and arm buttons, the browser |
| [9](frame-9-typefaces.png) | The three typefaces that the user chose from |
| [10](frame-10-what-gives-way.png) | What gives way as the window gets smaller |

## The lower area (#356)

| Picture | Shows |
| --- | --- |
| [1](lower-1-chain-of-eight-1440x800.png) | A chain of eight Devices on a laptop, two open and two selected |
| [2](lower-2-every-effect-1920x1080.png) | The lower area filling the window: every effect with its picture and all its settings |
| [3](lower-3-plugins-1440x800.png) | A plugin with several outputs, one with a sidechain, and one that crashed |
| [4](lower-4-cv-devices-1440x800.png) | The CV Devices: pitch and gate, CV level and clock |
| [5](lower-5-instrument-stack-1440x800.png) | An Instrument Stack with its Layers, zones and Macros, in an area dragged taller |
| [6](lower-6-audio-clip-1440x800.png) | The Clip tab for an audio clip with Anchors |
| [7](lower-7-notes-1440x800.png) | The Clip tab for a MIDI clip |
| [8](lower-8-scene-1440x800.png) | The Scene tab |
| [9](lower-9-source-1440x800.png) | The Source tab, with an LFO |
| [10](lower-10-other-sources.png) | The Source tab of every other kind of Source |
| [11](lower-11-while-mapping-1440x800.png) | What can be moved, while a Source waits for it |

[places-of-the-controls.md](places-of-the-controls.md) names the place of every control the app has.

## Perform, Patch view and every state (#357)

| Picture | Shows |
| --- | --- |
| [1](perform-1-controls-1440x800.png) | Perform with *Controls*, two rows of them, and one taken over by hand |
| [2](perform-2-devices-1440x800.png) | Perform with *Devices* |
| [3](perform-3-still-sounding-1440x800.png) | Perform with *Still sounding* under the countdown |
| [4](perform-4-patch-view-1440x800.png) | Perform with Patch view on |

| Picture | Shows |
| --- | --- |
| [1](states-1-patch-view-1440x800.png) | Patch view in Build, with the cables of all Sources |
| [2](states-2-dragging-a-cable-1440x800.png) | A cable being dragged from L1 to *Resonance* |
| [3](states-3-problems-1440x800.png) | The list of problems, opened |
| [4](states-4-keyboard-focus-1440x800.png) | Keyboard focus on *Resonance*, while the clip *Wide* is selected |
| [5](states-5-every-state.png) | Every state of a Slot, Scene, track name, strip, Device, control, Source and the transport |
| [6](states-6-every-state-in-grey.png) | The same in grey |

## The Timeline (#413)

The user approved these on 2026-12-23. `timeline.figcraft` holds them.

| Picture | Shows |
| --- | --- |
| [1](timeline-1-build-1440x800.png) | The Timeline in Build on a 13-inch laptop |
| [2](timeline-2-perform-1440x800.png) | In Perform, with one track that waits to go back and one that is with the Grid |
| [3](timeline-3-smallest-1280x720.png) | In the smallest window |
| [4](timeline-4-lanes-1440x800.png) | Lanes open: one that counts, one held by hand, one that a Range keeps from counting, one that rests |
| [5](timeline-5-tempo-and-lanes-1920x1080.png) | A larger screen, with the rows of tempo and time signature, the loop on, and Main's volume |
| [6](timeline-6-clip-of-the-timeline-1440x800.png) | The Clip tab for a clip of the Timeline, with a curve of Clip Modulation |
| [7](timeline-7-grid-1440x800.png) | The Grid of a Project that has a Timeline |
| [8](timeline-8-clip-automation-1440x800.png) | The Clip tab for a clip of a Slot, with its Clip Automation |
| [9](timeline-9-export.png) | The Export window before, during and after |
| [10](timeline-10-every-state.png), [11](timeline-11-every-state-in-grey.png) | Every state of a clip, a row, a lane, Record, the loop range, the tempo and an automated control, and the same in grey |

What they settle, where the spec leaves it open:

- A clip is filled solid only while it plays, as in the Grid. Others are tinted, with an outline in the track's colour.
- Small triangles at the foot of a clip say where its loop comes round. A double arrow says that it is reversed.
- The head of a row has the name and volume above, and below them the button for its lanes with their number, or the Grid clip that plays. *Back to Timeline* is short there: a turning arrow and *Back*, or the time left in a dashed frame.
- A Group's row shows the clips of its tracks as thin bars.
- The buttons *Tempo* (its rows), *Loop*, *Follow*, *Show all* and *Bars* or *Time* stand above the heads.
- In the Grid a line under the track names says what plays from the Timeline, or has *Back*. It is there only once something is on the Timeline, and takes the place of one Scene.
- Lanes of Main and Returns stay in sight at the bottom while the rows scroll.
- A held lane keeps its line, dashed, with the hand's value as a yellow line across it.

## Recording, takes and hardware (#477)

For [milestone 4](../spec/m4/09-window.md). Approved on 2026-12-23. `recording.figcraft` holds them.

| Picture | Shows |
| --- | --- |
| [1](recording-1-timeline-1440x800.png) | Three tracks are recorded into the Timeline, one with a dropout and an input that clipped |
| [2](recording-2-record-menu-1440x800.png) | The menu beside *Record*, with *Punch* on and three tracks armed |
| [3](recording-3-takes-1440x800.png) | Five takes under their track, with the parts that it uses, and a part selected |
| [4](recording-4-grid-1440x800.png) | The Grid: a Slot that records, one that waits, one to which notes are added |
| [5](recording-5-perform-1440x800.png) | The same in Perform |
| [6](recording-6-perform-timeline-1440x800.png) | The Timeline in Perform while it records |
| [7](recording-7-smallest-1280x720.png) | The smallest window while it records |
| [8](recording-8-transients-1440x800.png) | The Clip tab with transients, their sensitivity and *Quantize* |
| [9](recording-9-slices-1440x800.png) | The Clip tab of a clip in Slices |
| [10](recording-10-controller-1440x800.png) | Pitch bend under the notes of a MIDI clip |
| [11](recording-11-hardware-devices-1440x800.png) | A Hardware Instrument and two Hardware Effects, one without its input and in an Outboard |
| [12](recording-12-tuner.png) | The tuner: by hand, while it measures, when it cannot go on, and done |
| [13](recording-13-audio-settings.png) | The audio settings with inputs, round trip, Outboards, memory and disk, and *Measure round trip* |
| [14](recording-14-export-and-files.png) | Export in real time, *Remove unused files* and what was found after a crash |
| [15](recording-15-every-state.png), [16](recording-16-every-state-in-grey.png) | Every state of Record, arm, inputs, Slots, rows, takes and strips, and the same in grey |

What they settle, where the spec leaves it open:

- Red with a white line and a disc means that something records now, on Record, *Arm*, a Slot and a clip alike. A ring with a dot can record or will. Dashed waits, as everywhere. *Stop all sound* stays the only red thing with a loudspeaker and round ends.
- *Arm* is round, so that it is not taken for Mute or Solo. A track without an input has a dash in a dashed circle there, and one whose input is missing a warning sign.
- The level of an input is a narrow meter beside *Arm* in the rows, and one named *In* beside the track's meter in the strips. Notes that come in fill it white.
- The heads of the rows get 44 px wider for *Arm* and the input, 52 px in Perform.
- Record says two short lines, such as *Recording* and *3 tracks*. Below 1400 px of width, *Patch view* and *Lock* then keep only their signs, and the volume of the metronome is left out.
- *Keep* says how many minutes it reaches back, and is there only while a track is armed.
- Take rows are thin. The parts in use are tinted, with a bar along their top; the rest is an outline. A take that was broken off is dashed. *Listen* fills the row's take solid, since that is what plays then.
- *Add notes* is a plus at the right of a MIDI clip in its Slot, there only while the track is armed.
- In Perform the row *Next Actions* also says when a recording starts, and when it ends.
- The bright button of the tuner is always the one that Space or Return presses.

## CV (#538)

For [CV](../spec/m4/11-cv-tools.md). Approved on 2026-12-25. `cv.figcraft` holds them.

| Picture | Shows |
| --- | --- |
| [1](cv-1-patch-1440x800.png) | The CV tab: random notes of a scale for a synth and an oscillator of the modular, three modules open and three folded |
| [2](cv-2-all-folded-1440x800.png) | Eleven modules, all folded |
| [3](cv-3-smallest-1280x720.png) | In the smallest window |
| [4](cv-4-dragging-a-cable-1440x800.png) | A second cable from an LFO, dragged to an input that has one already |
| [5](cv-5-segments-1440x800.png), [6](cv-6-keyframes-1440x800.png), [7](cv-7-gate-sequencer-1440x800.png) | Segments with the list of where it goes, Keyframes and a Gate sequencer, open |
| [8](cv-8-scope-1440x800.png), [9](cv-9-scope-over-the-chain-1440x800.png) | A jack being dragged into the Scope, and the Scope over the Chain |
| [10](cv-10-every-module.png) | Every module, open and folded, the card of a CV level, and what is patched straight to a Hardware CV out |
| [11](cv-11-every-state.png), [12](cv-12-every-state-in-grey.png) | Every state of jacks, cables and modules, the menu of a cable and the settings, and the same in grey |
| [13](cv-13-expanded-1440x800.png) | Three rows of modules, with the tab expanded |
| [14](cv-14-one-row-of-three-1440x800.png) | The same at the usual height: one row in sight, the others by scrolling |
| [15](cv-15-project-1440x900.png) | The CV of the Project, in two rows |

What the user asked for on 2026-12-25, after the first drawings:

- A module is a strip as high as the tab, like an effect in the Chain. Open it shows all settings, folded its tag, its name and all its inputs and outputs.
- Any jack of any module takes any number of cables: an output splits, and an input mixes. What a module has to tell apart has a jack each: Logic has *A* and *B* and works on CV as well as on gates, and the VCA and the Attenuverter have four inputs, four outputs and *Mix*, folded too.
- Noise has a color.
- A module has a picture only where that helps to understand it. The Quantizer shows the notes that are chosen and the one that sounds, Noise how strong each frequency is. The Attenuverter has none.
- The Scope is a window into which points are dragged. No cable is drawn to it.
- Attenuverter and mixer are one module with several channels, each of which either only adds or can also turn over. The VCA has several channels too.
- LFO, Envelope and Segments have a gate while they rise, one while they fall, and a trigger at the end of each cycle, *EOC*.
- The Envelope has the modes AD, AR and ASR beside ADSR.
- *Div / Mult* either divides or multiplies gates, by a switch.
- Steps shows how many steps it has. Random has a choice of algorithms. What was Chance is called *Bernoulli Gate*.
- There can be several rows of modules, a button expands the tab while one works in it, and the Project has CV of its own.

What the drawings propose beside that:

- In the Attenuverter and the VCA a channel is a row: its input, its level with a jack, its switch or response, and its output. A channel whose own output is patched leaves the *Mix*; the arrow says which are in it.
- In Logic, *Gates | CV* says what comes out. With CV, *And* is the lower voltage, *Or* the higher and *Xor* the difference, so *Higher* and *Lower* are not needed beside them, there or in Compare.
- The strips stand in the rows and the order the user gives them. The tags beside the tabs are grouped by row, with a frame round the rows in sight. What comes in stands still at the left, what is driven at the right, while the strips between them scroll.
- Each setting that CV can move has its jack beside it. On a folded strip only those that something is patched to are seen.
- An Envelope shows only the stages of its mode, and under the curve how long the gate is on. *DAHDSR* has them all. *Loop* is a button of its own.
- Random has nine algorithms, each with a picture of how it moves, and shows only the settings that its own uses.
- The Quantizer has one output, which gives notes or CV, as the other end needs it.
- The Bernoulli Gate has two outputs, *Heads* and *Tails*, and no more. The rows of a Gate sequencer and the channels of Keyframes have names, not numbers.
- Under an output stands its voltage now, or its note, or *on*; where nothing moves, its range.
- Also with a picture: LFO, Envelope, Steps, Slew, Compare, Hold, Random, Segments and Keyframes. Without: Rectifier, Logic, Div / Mult, Bernoulli Gate, Notes to CV and Hardware CV in.
- The cables of the selected module are clear and the others faint. No cable hangs below the tab.
- *Goes to* folds a list out of a strip, as a sidechain does: where its outputs go, with strength and *±*.
- The tab *CV* takes the place of *Source*, so there are still four tabs. *Pad | Project* beside them says whose CV it is, and the row of tags goes to a module. The outputs of the Project's modules are at the left of every track's tab as well.
- *Expand* is the button that fills the window, which in this tab says its name. It is called *Shrink* while the tab fills it.
- An input's plug has the tag of what comes in, or a number if several add up. The transport, launches and notes have a triangle.
- While a cable is dragged, what takes it has a ring, the rest is dim, and a line says what letting go does.
- The colour says the family: green shapes, pink are gates, violet is chance, blue are curves. The user can change it, and the tag says the same without it.
- The Scope stays open over any tab and does not block what is under it, since the points come from there. It is moved by its head.

## What was agreed

**Two layouts of one window.** Perform is for playing live with a modular, Build for making tracks. The transport, track order, colours, Sources, clicks and shortcuts are the same in both, and switching never interrupts the sound. Evenflow opens in the layout used last, remembered on the computer; the first time, in Build.

| | Perform | Build |
| --- | --- | --- |
| Grid | Large Slots and Scenes, read from arm's length to about 1 m | Compact |
| Next Actions | Time left on every track that has one waiting, and the soonest one large | Beside the Grid, for the selected clip |
| CV outputs | Large: voltage, its place in the range, clipping | One line each |
| Mixer | Level, Mute and Solo, with the Returns | Also pan, Sends, input and output |
| Lower area | Two tabs: *Controls* (Macros and chosen controls) and *Devices* | Four tabs: *Chain*, *Clip*, *Scene*, *Source* |

It is played with mouse and keyboard, not touch. Clip names in Perform are 22 px. On a 13-inch laptop Perform shows 8 Scenes and one row of controls; a second row comes by dragging the lower area taller.

**The frame.**

- *Grid | Timeline* is a switch of its own, apart from *Perform | Build*. It is hidden until there is a Timeline, and its place, above the Scenes, stays free. In the Timeline tracks are rows, with level, Mute and Solo at the left.
- The left panel has tabs, *Sources* and later *Browser*, and folds to a thin strip.
- Clock out, dropouts, CPU and saved state are in the status bar.
- Returns and Main stay in place at the right in both layouts, in at most a third of the width. A thin strip shows all tracks and jumps to one on a click.
- On a small window the left panel folds first, then the strips shrink to level, Mute and Solo, then the lower area gets shorter. The Grid shrinks last, and the transport and stop buttons never go away. That order holds where width runs short: in a wide but low window the strips may shrink while the left panel stays open.

**Stopping sound.** *Stop all sound* (Ctrl+Shift+Space) is a red button beside Stop, clearly different from it, always in sight, and asks nothing. *Clear sound* empties the effects of one track, Group, Return or Main while its clip plays on. It is in the right-click menu, and in Perform also in *Devices* and in *Still sounding*: a list under the countdown of what sounds with no clip playing, which is there only when there is something to list.

**Lower area.** A Device is a card, either open with all its controls or folded to a narrow strip with name, on/off and level. The area can be dragged taller, and a key makes it fill the window.

**Sources.** Three groups that fold: *This track*, *Notes and voices*, *Project*. A tag is a letter and a number, such as L1 or E2, and is shown wherever the Source is mapped. Tags are unique in the Project, but for the Sources of notes, which are N1 to N3 (velocity, pitch, random) on every track.

**Patch view.** A button shows a 3.5 mm jack at every Modulation Source and Destination, and the mappings as cables. A cable hangs from its two plugs under its own weight, as in a rack: the further apart they are, the lower it sags. While it is dragged, it hangs from the pointer. Dragging from jack to jack maps, dragging a plug off removes the mapping. Only the selected Source's cables are shown, with a switch for all. A slider beside the button sets the cables' opacity, remembered on the computer; plugs keep full strength and carry the Source's tag. *Map* stays an equal way to map.

**Taking over.** Taking hold of a control that a Range drives pauses that mapping until *Release*, and the control shows clearly that it is held. The same rule is meant for automation.

**Lock** is a switch against accidental edits. It never blocks playing, and is separate from the layout.

**Problems.** The status bar shows the worst problem and a count; a click opens the list. Nothing opens over the Grid by itself.

**Controls.** A drag starts from the present value and never jumps, and its distance does not depend on how long the slider is drawn. Shift is ten times finer. A double-click on the number types a value, on the slider resets it.

**Keyboard and screen readers.** Every control has a name for screen readers and works from the keyboard on all systems. Screen readers themselves are promised on Windows and macOS only.

**Marks.** Each Modulator has a colour and a tag. An Offset is hatched around the value; a Range is a band with a hollow handle. Hatching means an Offset and nothing else. Only playing clips are filled solid; a waiting one is dashed, with its time left. No state is told by colour alone.

## Agreed with the drawings

The user approved all the drawings on 2026-12-22 (#358), after the patch cables were made to hang. With them they agreed to these points, which are what the new look is built to.

- Sizes: the left panel folds by itself below 1600 px of width, and the user can open or fold it at any size. The smallest window is 1280 × 720.
- While there is height, the strips keep their rows and scroll; when fewer than four of the rows find room they shrink to level, Mute and Solo.
- The folded left panel is not empty: it keeps the Sources' tags and all CV outputs, in Perform with their volts.
- With more Returns than find room, the Returns scroll and Main stays.
- The strip of all tracks also shows what plays (solid), waits (dashed), is muted (M) or clips (triangle), and has *+ Track* at its end.
- *Stop all sound* has round ends, a crossed-out loudspeaker and its name in words. Record will stand left of Play, away from it.
- A clip that is switched off has a crossed circle in place of the play sign, and no hatching any more. A missing file has a warning sign there.
- A Send before the fader has a hollow handle.
- *Settings...* moves to the status bar, beside the audio status.
- The rows of the strips that the frame's first pictures lacked: *Pre* or *Post* beside each Send, *Taken at* (Pre fx, Post fx or Post, in place of *Before effects*, *After effects* and *After the strip*) with *Mon*, *Delay* and the Macros. *Taken at* is there only when the input is another track. *Show all rows* brings them back where the strips have shrunk.
- *+ Device* adds everything a chain takes: an Instrument, an effect, a Stack, a CV level or a clock. Moving, removing, copying to the other state, *Unstack* and saving are in the card's menu; a card is also dragged by its head.
- A card has its picture above its settings when the area is taller than about 350 px, and lays the settings out in columns, so nothing on a card scrolls. A narrow card has A/B and *Presets* in its menu.
- A strip beside the tabs shows the whole chain and what of it is in sight; a click goes to a Device.
- A sidechain and a plugin's further outputs fold out of the card's right side.
- Notes in and notes out are a card of their own at the start of a MIDI Track's chain.
- An open Stack has its path at the top; its Layers and their zones at the left, its Macros in the middle, the chain of the chosen Layer at the right.
- The Scene tab also lists what launching the Scene does to each track.
- The Source tab has the settings at the left and every mapping at the right.
- While a Source waits for what it is to move, every setting it can move has a frame in the Source's colour and a plus; *Cancel mapping* or Esc ends it.
- Taking over by hand: *Release* stands on the control, its Range is a dashed outline until then, and *Release all* is at the right of the tabs while anything is held.
- *Devices* in Perform has *Clear sound of* the whole track at the right of the tabs. Beside *Freeze* the button is only called *Clear*.
- With *Still sounding* the countdown gets smaller to make room. Feedback of 100 % or more is listed even while a clip plays.
- Patch view: a jack is beside its control and takes the place of the tag there. The folded left panel is wider while Patch view is on in Build. The switch for all cables is two buttons, the selected Source's tag and *All*. In *All* the selected Source's cables are stronger.
- A cable to something out of sight ends in a label beside the tabs of the lower area; a click goes there.
- While a cable is dragged, every jack it may go to has a ring in the Source's colour.
- The list of problems stands on the status bar's button, over the lower area, and has an action for each problem. The worst is first: a crash, CV clipping, a lost clock, a missing file, dropouts.
- With two rows of controls open, Perform shows 7 Scenes on the laptop in place of 8.
- Keyboard focus is a yellow line outside the control with a dark gap; selection is a white line on it. F6 goes from area to area, the arrows move inside one, Tab goes from control to control.
- Slots have small marks for a Next Action and for the launch modes other than *Trigger*. The Next Action's mark gives way to a long name. Perform leaves them out: there the row *Next Actions* says more.
- What waits to stop keeps its fill, with a square and the time left.
- A control that does nothing at present, such as *Rate* while *Sync* is on, is dashed.
- A muted track's **M** is filled; the **M** of a track that is silent because another is soloed is dashed. A Return that is solo safe has a line under its **S**.
- *Tempo* says so when it follows a MIDI clock, and when that clock is lost.

## Playing, and the rest of the toolbox (#572)

For [milestone 5](../spec/m5/10-window.md). Approved on 2026-12-31. `playing.figcraft` holds them.

| Picture | Shows |
| --- | --- |
| [1](playing-1-browser-1440x800.png) | The browser with sounds, one of which plays, and *Tempo sync* with two others |
| [2](playing-2-smallest-1280x720.png) | The smallest window with the browser open on presets |
| [3](playing-3-map-controllers-1440x800.png), [4](playing-4-while-mapping-1440x800.png) | *Map controllers* is on: the list of mappings, and the Chain meanwhile |
| [5](playing-5-cue-and-crossfader-1920x1080.png) | *Cue* and the crossfader, the places in the Grid, and a frozen track |
| [6](playing-6-perform-1440x800.png) | The same in Perform |
| [7](playing-7-note-tools-1440x800.png) | The tools of the note editor, and notes that are off, have a chance or repeat |
| [8](playing-8-groove-and-expression-1440x800.png) | A groove, with outlines where the notes are heard, the bends of single notes, and their Pressure |
| [9](playing-9-midi-effects-1440x800.png) | The six MIDI effects, four open and two folded |
| [10](playing-10-seven-effects-1920x1080.png) | The seven effects |
| [11](playing-11-frozen-and-places-1440x800.png) | The Timeline with places and with tracks that are frozen or being frozen; the Devices of a frozen track |
| [12](playing-12-settings.png) | MIDI ports with *Remote* and MPE, the cue output, tunings, *Tempo sync*, *Bounce*, and recording a voltage |
| [13](playing-13-menus-and-find.png) | The menus, *Find*, and the voltages of each note |
| [14](playing-14-every-state.png), [15](playing-15-every-state-in-grey.png) | Every state, and the same in grey |

What they propose, where the spec leaves it open:

- The browser shares the left panel with CV, as a tab. A magnifying glass in the folded panel opens it. *Sounds and files* is called *Sounds* on its button.
- *Map controllers* is a button with two faders and two pads, left of *Lock*. While it is on, everything that can be mapped has a frame; what is mapped has a thicker one and the name of its knob, and a Slot the number of its pad.
- A knob that waits to be picked up is a thin yellow line through the control, with an arrow the way it has to be turned.
- *Cue* and *A | B* are one row in each strip, under Mute and Solo. The crossfader, the cue's volume and its *Mix* are over the Returns and Main. A *Hide* at the left puts all of it away. CV tracks have none of it.
- In the Grid the places are flags after *Go to*, under the next change. In Perform the countdown gets smaller to make room for them.
- *Tempo sync* is a button between the tempo and the signature that says *Off*, *Alone* or how many others there are.
- The settings of a MIDI clip are five tabs at its left: *Clip*, *Scale*, *Groove*, *Tools* and *Make*. The rows of the scale are lighter.
- A note that is off is a dashed outline with a stroke, one with a chance has a die, one that repeats is cut into its repeats.
- On a small keyboard, a ring is a note that comes in and a disc one that goes out.
- A folded MIDI effect has a light for notes in place of a level.
- What is frozen has a snowflake: its clips, its Devices and its row, there with *Frozen* in words. In the strips *Frozen* stands beside the meter. Its Devices show their values without controls.

*Freeze* is also the name of a setting of Delay and Reverb, and of a button in Perform. Both keep it, as drawn; the snowflake is only for frozen tracks.

## Where the window differs

The drawings stay as the user approved them. Building them showed that some things are better, or have to be, otherwise:

- Values are written "42%", not "42 %". The peak in a meter is fainter behind the average.
- The tempo has no + and - buttons: it is typed, dragged, or stepped with the wheel.
- A CV output that clips has no *Go to track* in the list of problems, since the problem knows its output but not the track.
- The panel beside the Grid says "and n more" when several changes are due together.
- A folded sidechain stays on the card as a narrow strip with its name.
- The outputs of the voices of a pitch and gate device are rows, not a table, so that every voice fits without scrolling.
- The numbers of the parametric EQ's bands are in two rows of four.
- In the strips, *Release* takes the place of the Source's tag.
- In Perform the numbers and buttons of the strips are not enlarged, and *Stop all clips* has no stop sign. Selecting a Source or a clip there does not change the tab.
- *Cue*, *A* and *B* are hidden at first, as the delays are: *Hidden rows* shows them, and choosing a cue output does. The curve of the crossfader is in the menu of the crossfader and not in the audio settings, since it belongs to the Project.
- The list of mappings has columns for the control and its port in place of a name for each knob, *Mode* for *Pick-up*, and a button *Map a command...*.
- *Map controllers* gives way in the smallest window while *Patch view* is on: it is then in the menu *View*, and on Ctrl+Shift+M.
- A Group, a Return or Main is listed under *Still sounding* only when nothing that goes into it is.

## Typeface

IBM Plex Sans Condensed, chosen by the user on 2026-12-22. Its licence is the [SIL Open Font License 1.1](../../app/fonts/IBMPlexSansCondensed-OFL.txt), with the Reserved Font Name "Plex"; the files in [app/fonts/](../../app/fonts/) come from `google/fonts`, `ofl/ibmplexsanscondensed`. Its figures have one width without any font feature. It has no ♯ or ♭, so note names are written with "#", such as A#3. Install it from there before opening the FigCraft file, or its text is drawn in another font.

[Picture 9](frame-9-typefaces.png) is the comparison it was chosen from, with Archivo Narrow and Roboto Condensed (both also under the SIL Open Font License 1.1). Their files are not kept here, so the script leaves that sheet out unless they are put in `app/fonts/` as `ArchivoNarrow.ttf` and `RobotoCondensed.ttf`.

## Drawing and measuring

The drawings are generated: `draw/frame.py` lays a window out at any size, `draw/parts.py` draws the controls, `draw/devices.py`, `draw/clips.py` and `draw/sources.py` the tabs of the lower area, `draw/perform.py`, `draw/patch.py` and `draw/states.py` what #357 adds, `draw/timeline.py`, `draw/recording.py`, `draw/cv.py` and `draw/playing.py` what milestones 3 to 5 add, `draw/projects.py` has the invented Projects.

```sh
python3 docs/design/draw/build.py --check   # only measures
python3 docs/design/draw/build.py ~/evenflow-drawings   # draws there, through FigCraft's command line
```

The check fails when a text has a contrast under 4.5:1, an outline or sign that shows a control is under 3:1, a target is under 24 × 24 px without the spacing WCAG 2.2 (2.5.8) asks for, or text is cut off or overlaps. It works on the drawn shapes, not on the pictures. Cables are not measured: they lie over the names, which is what their opacity is for. When the pictures are drawn, it also compares every two states of a kind on the grey sheet, point by point, and fails when they hardly differ.
