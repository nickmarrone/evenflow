# Milestone 5: playing, and the rest of the toolbox

Agreed with the user on 2026-12-31, who settled the [open points](open-points.md). Values marked *(proposed)* are starting points and may still change once they can be used.

It adds to [milestone 1](../m1/README.md), [milestone 2](../m2/README.md), [the new look](../look/README.md), [milestone 3](../m3/README.md) and [milestone 4](../m4/README.md), whose rules stay as they are except where a file here says otherwise.

Knobs and pads that play Evenflow, a cue output and a crossfader; tools for notes, and grooves; tunings and expression for single notes; seven more effects and the MIDI effects; freezing and bouncing; a browser; tempo sync over the network, places on the Timeline, and voltages recorded.

| File | Requirement ids |
|---|---|
| [Controllers, cue and crossfader](01-controllers.md) | MAP, GRID-80 on, CUE, XFD |
| [Working on notes, and grooves](02-notes-and-grooves.md) | NOTE, GRV |
| [Tunings, and expression for single notes](03-tunings-and-mpe.md) | SCL, MPE |
| [More effects](04-effects.md) | FX-9 on, LIM, GAT, SAT, DST, CHO, PHA, FLA |
| [MIDI effects](05-midi-effects.md) | MFX, ARP, CHD, SCA, LEN, NRN |
| [Freeze and bounce](06-freeze-and-bounce.md) | FRZ, BNC |
| [The browser](07-browser.md) | BRW |
| [Tempo sync, places and recorded voltages](08-sync-places-and-voltages.md) | SYNC-19 on, TLN-14 on, REC-40 on, TOOL-73 on |
| [Project and performance](09-project-and-performance.md) | PRJ-54 on, PERF-21 on |
| [The window](10-window.md) | UI-158 on |
| [Acceptance](11-acceptance.md) | TEST-26 on, scenarios 64 on |
| [The Classic Filter](12-classic-filter.md), added on 2027-01-01 | CLF, PERF-27, TEST-32 |
| [The Multiband Compressor](13-multiband-compressor.md), added on 2027-01-02 | MBC, PERF-28, TEST-33 |
| [The Classic Compressor](14-classic-compressor.md), added on 2027-01-02 | CLC, PERF-29, TEST-34 |

Beside them: the [open points](open-points.md), a [split into tickets](tickets.md) and the [coverage list](coverage.md).

## Not in milestone 5

| What | Where it goes |
|---|---|
| Ready-made support for controllers by name; a scripting API | After 1.0 |
| Takes in Slots | Not planned |
| Freezing up to a chosen Device ([Q8](open-points.md#q8)) | Not planned |
| Sounds from the internet in the browser | Not planned |
| Audio to MIDI | After 1.0 |

## Where it is hard

- **A knob that takes over** ([MAP-5](01-controllers.md)). It has to behave as a hand on the control does towards Ranges, lanes, *Record* and *Release*, with pick-up on top.
- **Notes from notes** ([MFX-2](05-midi-effects.md)). Every way to stop, locate, loop or switch has to end what an arpeggiator started.
- **Expression through two formats** ([MPE-5](03-tunings-and-mpe.md)). CLAP and VST3 say it differently, and plugins support it unevenly.
- **Frozen and yet the same** ([FRZ-3](06-freeze-and-bounce.md), [FRZ-6](06-freeze-and-bounce.md)). Loops with tails, and modulation that comes from elsewhere.
- **Aliasing at a bearable cost** ([FX-9](04-effects.md)).

## What it changes in the milestones before

Each will say so where it stands, with the ticket that builds it.

- [SYNC-4](../m1/07-cv-and-sync.md): *Remote* does something.
- [MID-3](../m1/04-midi-clips.md): a note has more than pitch, time and velocity ([NOTE-3](02-notes-and-grooves.md), [NOTE-6](02-notes-and-grooves.md), [MPE-2](03-tunings-and-mpe.md)).
- [CV-11](../m1/07-cv-and-sync.md): pitch follows the tuning ([SCL-4](03-tunings-and-mpe.md)).
- [TRK-1](../m1/05-tracks-and-mixer.md): MIDI effects are built in.
- [GRID-35](../m2/01-launching.md): a pad is a Slot's own control too ([GRID-80](01-controllers.md)).
- [VOX-4](../m2/04-modulators.md): some VST3 parameters work voice by voice ([MPE-6](03-tunings-and-mpe.md)).
- [VOX-1](../m2/04-modulators.md): all CV modules can be per voice ([TOOL-73](08-sync-places-and-voltages.md)).
- [REC-23](../m4/02-recording.md): expression is recorded with the note ([MPE-3](03-tunings-and-mpe.md)).

## New terms

They are in the [glossary](../../../GLOSSARY.md), as proposals: *Controller mapping*, *Pick-up*, *Cue*, *Crossfader*, *Place*, *Groove*, *Tuning*, *Expression*, *Freeze*, *Bounce*, *Browser*, *Tempo sync*.
