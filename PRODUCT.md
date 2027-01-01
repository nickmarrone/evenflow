# Product

<!-- impeccable:product-schema 1 -->

## Platform

web

## Users

**Primary: eurorack musicians.** They combine a modular system with a computer, and need clips, notes, CV and clock in one place. Their needs settle design conflicts. Their job is to compose, perform and record music in which the computer and the modular play as one instrument.

Musicians without a modular, who work with plugins and MIDI gear only, are served too, but do not set the priorities.

Linux is the daily platform. Windows and macOS are built and tested in CI, and get releases from milestone 6.

## Product Purpose

Evenflow is a digital audio workstation for composing, performing and recording, with deep modulation and first-class eurorack and MIDI integration.

It works when a musician can launch audio and MIDI clips in time with each other, play a modular and MIDI gear from the same Project, modulate any of it, and trust it to keep playing.

## Positioning

Three things are central:

- **CV is a first-class output.** Calibrated polyphonic pitch and gate, modulation, clock and reset go to eurorack from Evenflow itself, without an extra plugin.
- **Modulation reaches everything.** Any Modulation Source can drive any parameter, plugin parameter, CV output or other Modulation Amount, as an Offset or a Range. Modulation per voice is part of milestone 2.
- **It is free and open.** AGPLv3, with a public behaviour spec, and Projects saved as folders with a readable JSON document.

## Operating Context

The window has to work in four situations. Where they conflict, the studio desk wins.

1. **At a studio desk:** close to a large or high-resolution display, with mouse and keyboard, in long sessions.
2. **Beside the hardware:** hands on the modular or a controller, glancing at the screen from further away.
3. **Live on stage:** low light, time pressure, and audible mistakes.
4. **On a laptop:** the Grid, the mixer and the detail area compete for room.

It is used together with DC-coupled audio interfaces (the MOTU UltraLite mk3 is the reference one), eurorack modules, MIDI gear, VCV Rack, VST3 and CLAP plugins, and JACK or PipeWire with a patchbay.

## Capabilities and Constraints

**Kind of application.** Evenflow is a native desktop application in C++20 with JUCE, not a web page. `web` above is only the closest value the design tooling accepts: it has none for desktop. HTML, CSS, browser and mobile advice does not apply directly. UI code lives in `app/`; the engine never depends on JUCE.

**What it does today.** Milestone 1: the Grid with Scenes, audio and MIDI clips, stretching to tempo, a mixer, plugins in Sandboxes, the LFO, CV and clock out, MIDI clock in and out, autosave and undo. Milestone 2: Groups, Returns, Sends, Stacks, more Modulators, built-in effects, Next Actions. Milestone 3: the Timeline, recording a performance from the Grid onto it, automation of every Destination, Clip Automation and Clip Modulation, tempo and time signature changes, export and Consolidate. Milestone 4: recording audio and MIDI with Takes, files played from the disk, Slices, Hardware Instruments and Effects, the tuner, and CV modules with cables, the Scope and Hardware CV in. Milestone 5: controllers mapped to anything, cue and crossfader, tools for notes, grooves, tunings, MPE, seven more effects, MIDI effects, freeze and bounce, the browser, tempo sync over the network, places, and recorded voltages. The order is in `docs/spec/roadmap.md`.

**Rules that design work must keep** (`docs/spec/m1/10-ui.md`, `docs/spec/m2/07-project-ui-and-performance.md`):

- Every action is reachable by mouse; common actions have keyboard shortcuts (UI-20).
- Every continuous control accepts a typed value, can be reset, and shows its value and unit while it moves (UI-21).
- Problems are shown where they are and in one status area, never as a modal dialog during playback (UI-22).
- The window follows the display's scale factor and stays under 50 ms per frame while the engine is loaded (UI-23).
- New buttons, menu items, dialogs and shortcuts need a window test and a row in `tests/ui/controls.md`.

**Terminology.** `GLOSSARY.md` decides every name, including the words to avoid. Glossary terms are capitalised.

**Cleanroom.** Design only from `docs/spec/` and `docs/adr/`. `vendor/` is off limits. Evenflow's look must not imitate the reference product's, nor use its names for features, devices, views or file formats (ADR 0002).

**Timing of the look.** Evenflow's own look was built between milestones 2 and 3 (`docs/spec/look/`).

## Brand Commitments

- The name is Evenflow.
- The manual's voice is plain, direct and factual: it says what a thing does, and what is not there yet.
- There is no logo, icon, typeface or palette commitment. The current colours are JUCE's defaults with a few additions, not an identity.

## Evidence on Hand

- `docs/manual/`: a full manual of milestone 5, with pictures of the real window in `docs/manual/pictures/`. They show test plugins, whose names are not real products.
- `docs/testing-the-window.md`: how to drive the window from a script and take its picture.
- `docs/hardware/ultralite-mk3.md`: notes on the reference interface.
- There are no releases, testimonials, press or user numbers. Do not invent any.

## Product Principles

1. **The modular is part of the instrument.** CV, gates and clock get the same care and visibility as audio and notes.
2. **Nothing interrupts playing.** Problems are reported without stopping or covering the music.
3. **Modulation is always visible and traceable.** What moves, what moves it and by how much can be seen.
4. **Dense at the desk, clear at a glance.** Full control comes first; playing, pending and problem states still read from a distance and in the dark.
5. **Every value is exact.** Anything that can be dragged can also be typed, read with its unit and reset.

## Accessibility & Inclusion

- Text and controls meet WCAG AA contrast, also on colours that the user chose for tracks and clips.
- No state is told by colour alone: playing, pending, muted, offline and clipping also differ in shape, text or position.
- Every action can be reached from the keyboard, with visible focus. This goes further than UI-20, which asks for shortcuts for common actions only; the spec does not say it yet.
