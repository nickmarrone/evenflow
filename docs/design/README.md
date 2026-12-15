# Design of the main window

**Status:** agreed as a direction on 2026-12-15, to be built after milestone 2. Until then the window stays plain ([UI-38](../spec/m2/07-project-ui-and-performance.md)). This is a design, not the spec: code is written from [docs/spec/](../spec/README.md), which has to be changed first (see below). [PRODUCT.md](../../PRODUCT.md) says who it is for.

`main-window.figcraft` is the source and opens in FigCraft. Its first page has the five windows below, its second the parts they are made of. The pictures are exported from it.

| Picture | Shows |
| --- | --- |
| [1](main-window-1-perform.png) | Perform |
| [2](main-window-2-build.png) | Build, with a track's chain |
| [3](main-window-3-build-clip.png) | Build, with the note editor |
| [4](main-window-4-build-patch-view.png) | Build, with Patch view on |
| [5](main-window-5-build-connecting.png) | Build, while a cable is dragged from a Modulator |

## What was agreed

**Two layouts of one window.** Perform is for playing live with a modular, Build for making tracks. The transport, track order, colours, Modulators, clicks and shortcuts are the same in both, and switching never interrupts the sound.

| | Perform | Build |
| --- | --- | --- |
| Grid | Large Slots and Scenes, read from a distance | Compact |
| Next Actions | Time left on every track that has one waiting, and the soonest one large | Beside the Grid, for the selected clip |
| CV outputs | Large: voltage, its place in the range, clipping | One line each |
| Mixer | Level, Mute and Solo, with the Returns | Also pan, Sends and output |
| Bottom area | The selected track's Macros, and controls the user chooses | The chain or the clip editor |

**Patch view.** A button shows a 3.5 mm jack at every Modulation Source and Destination, and the mappings as cables. Dragging from jack to jack maps, dragging a plug off removes the mapping, and clicking a plug opens its Amount. Plugged cables run in the gaps between panels, so that they cover no label.

**Marks.** Each Modulator has a colour and a tag (L1, E1). An Offset is hatched around the value; a Range is a band with a hollow handle. Only playing clips are filled solid; a pending one is dashed, with its time left. No state is told by colour alone.

## Still open

- Lock, a button against accidental edits: the drawings have it on in Perform and off in Build. Proposed: it is separate, and switching layout never changes it.
- The names Perform, Build, Patch view and Lock are working names, not yet in the [glossary](../../GLOSSARY.md).
- More tracks than fit. Proposed for Perform: the tracks scroll, and the Returns, Main and the next change stay in place.
- Outlines of empty Slots and boxes have a contrast of 2.0 to 2.8:1. All text was measured at 4.5:1 or more; outlines that are needed to find a control should reach 3:1.
- The typeface. The drawings use Liberation Sans Narrow, as a stand-in.
- Not drawn: Perform with Patch view, a laptop screen, a large Project, keyboard focus.

## Before it is built

1. Change the spec: UI-1 (one fixed arrangement today), and new requirements for the layouts, Patch view, Lock, the chosen controls and full keyboard use.
2. Add the names to the glossary.
3. Build first, then Perform from the same parts.
