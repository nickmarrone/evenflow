# Design of the main window

**Status:** agreed as a direction on 2026-12-15, reviewed and decided further on 2026-12-22. The drawings are being made again ([#355](https://github.com/nickmarrone/evenflow/issues/355) to [#357](https://github.com/nickmarrone/evenflow/issues/357)) and wait for approval in [#358](https://github.com/nickmarrone/evenflow/issues/358). Nothing of the new look is built before that; until then the window stays plain ([UI-38](../spec/m2/07-project-ui-and-performance.md)). This is a design, not the spec: code is written from [docs/spec/](../spec/README.md), which changes first ([#359](https://github.com/nickmarrone/evenflow/issues/359)). [PRODUCT.md](../../PRODUCT.md) says who it is for.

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
| [9](frame-9-typefaces.png) | Three typefaces side by side |
| [10](frame-10-what-gives-way.png) | What gives way as the window gets smaller |

The lower area in these pictures is a sketch; #356 draws it. Patch view is still the drawing of 2026-12-15, until #357: [Patch view on](main-window-4-build-patch-view.png) and [a cable being dragged](main-window-5-build-connecting.png).

## What was agreed

**Two layouts of one window.** Perform is for playing live with a modular, Build for making tracks. The transport, track order, colours, Sources, clicks and shortcuts are the same in both, and switching never interrupts the sound. Evenflow opens in the layout used last, remembered on the computer; the first time, in Build.

| | Perform | Build |
| --- | --- | --- |
| Grid | Large Slots and Scenes, read from arm's length to about 1 m | Compact |
| Next Actions | Time left on every track that has one waiting, and the soonest one large | Beside the Grid, for the selected clip |
| CV outputs | Large: voltage, its place in the range, clipping | One line each |
| Mixer | Level, Mute and Solo, with the Returns | Also pan, Sends, input and output |
| Lower area | Two tabs: *Controls* (Macros and chosen controls) and *Devices* | Four tabs: *Chain*, *Clip*, *Scene*, *Source* |

It is played with mouse and keyboard, not touch.

**The frame.**

- *Grid | Timeline* is a switch of its own, apart from *Perform | Build*. In the Timeline tracks are rows, with level, Mute and Solo at the left.
- The left panel has tabs, *Sources* and later *Browser*, and folds to a thin strip.
- Clock out, dropouts, CPU and saved state are in the status bar.
- Returns and Main stay in place at the right in both layouts, in at most a third of the width. A thin strip shows all tracks and jumps to one on a click.
- On a small window the left panel folds first, then the strips shrink to level, Mute and Solo, then the lower area gets shorter. The Grid shrinks last, and the transport and stop buttons never go away.

**Stopping sound.** *Stop all sound* (Ctrl+Shift+Space) is a red button beside Stop, clearly different from it, always in sight, and asks nothing. *Clear sound* empties the effects of one track, Group, Return or Main while its clip plays on. It is in the right-click menu, and in Perform also in *Devices* and in *Still sounding*: a list under the countdown of what sounds with no clip playing, which is there only when there is something to list.

**Lower area.** A Device is a card, either open with all its controls or folded to a narrow strip with name, on/off and level. The area can be dragged taller, and a key makes it fill the window.

**Sources.** Three groups that fold: *This track*, *Notes and voices*, *Project*. A tag is a letter and a number, such as L1 or E2, and is shown wherever the Source is mapped.

**Patch view.** A button shows a 3.5 mm jack at every Modulation Source and Destination, and the mappings as cables. Dragging from jack to jack maps, dragging a plug off removes the mapping. Only the selected Source's cables are shown, with a switch for all. A slider beside the button sets the cables' opacity, remembered on the computer; plugs keep full strength and carry the Source's tag. *Map* stays an equal way to map.

**Taking over.** Taking hold of a control that a Range drives pauses that mapping until *Release*, and the control shows clearly that it is held. The same rule is meant for automation.

**Lock** is a switch against accidental edits. It never blocks playing, and is separate from the layout.

**Problems.** The status bar shows the worst problem and a count; a click opens the list. Nothing opens over the Grid by itself.

**Controls.** A drag starts from the present value and never jumps, and its distance does not depend on how long the slider is drawn. Shift is ten times finer. A double-click on the number types a value, on the slider resets it.

**Keyboard and screen readers.** Every control has a name for screen readers and works from the keyboard on all systems. Screen readers themselves are promised on Windows and macOS only.

**Marks.** Each Modulator has a colour and a tag. An Offset is hatched around the value; a Range is a band with a hollow handle. Hatching means an Offset and nothing else. Only playing clips are filled solid; a waiting one is dashed, with its time left. No state is told by colour alone.

## Proposed in the drawings

Not agreed yet; for the user to look at in #358.

- Sizes: the left panel folds by itself below 1600 px of width, and the user can open or fold it at any size. The smallest window is 1280 × 720.
- While there is height, the strips keep their rows and scroll; when fewer than four of the rows find room they shrink to level, Mute and Solo.
- The folded left panel is not empty: it keeps the Sources' tags and all CV outputs, in Perform with their volts.
- With more Returns than find room, the Returns scroll and Main stays.
- The strip of all tracks also shows what plays (solid), waits (dashed), is muted (M) or clips (triangle), and has *+ Track* at its end.
- *Stop all sound* has round ends, a crossed-out loudspeaker and its name in words. Record will stand left of Play, away from it.
- A clip that is switched off has a struck-out play sign, in place of the hatching it had.
- A Send before the fader has a hollow handle.
- *Settings...* moves to the status bar, beside the audio status.
- The Sources of notes have the tags N1 to N3, the same on every track.

## Typefaces

One is to be chosen in #358. The drawings use IBM Plex Sans Condensed. All three have figures of one width without any font feature, and none has ♯ or ♭, which would come from another font.

| Typeface | Licence | Taken from |
| --- | --- | --- |
| IBM Plex Sans Condensed | [SIL Open Font License 1.1](fonts/IBMPlexSansCondensed-OFL.txt), Reserved Font Name "Plex" | `google/fonts`, `ofl/ibmplexsanscondensed` |
| Archivo Narrow | [SIL Open Font License 1.1](fonts/ArchivoNarrow-OFL.txt) | `google/fonts`, `ofl/archivonarrow` |
| Roboto Condensed | [SIL Open Font License 1.1](fonts/RobotoCondensed-OFL.txt) | `google/fonts`, `ofl/robotocondensed` |

The files are in [fonts/](fonts/), for the drawings only. Install IBM Plex Sans Condensed from there before opening the FigCraft file, or its text is drawn in another font.

## Drawing and measuring

The drawings are generated: `draw/frame.py` lays a window out at any size, `draw/parts.py` draws the controls, `draw/projects.py` has the invented Projects.

```sh
python3 docs/design/draw/build.py --check   # only measures
python3 docs/design/draw/build.py ~/evenflow-drawings   # draws there, through FigCraft's command line
```

The check fails when a text has a contrast under 4.5:1, an outline or sign that shows a control is under 3:1, a target is under 24 × 24 px without the spacing WCAG 2.2 (2.5.8) asks for, or text is cut off or overlaps. It works on the drawn shapes, not on the pictures.

## Before it is built

1. The lower area for all of milestone 2 (#356), then Perform, Patch view and every state (#357).
2. The user approves the drawings and chooses a typeface (#358).
3. The spec and the [glossary](../../GLOSSARY.md) change (#359). Perform, Build, Patch view, Lock and Sources are working names until then.
4. Build first, then Perform from the same parts.
