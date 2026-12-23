# Milestone 3: Timeline and automation

**A draft for the user to decide on, not an agreed spec.** Written on 2026-12-22 for [#379](https://github.com/nickmarrone/evenflow/issues/379). The [open points](open-points.md) are 14 questions to answer in one sitting, one of them (Q6) decided since, each with a recommendation; the files are written as if each were answered with "yes".

It adds to [milestone 1](../m1/README.md), [milestone 2](../m2/README.md) and [the new look](../look/README.md), whose rules stay as they are except where a file here says otherwise.

Clips placed in time beside the Grid, with each track playing one or the other; recording a performance from the Grid into the Timeline; automation of every Destination; envelopes inside clips; tempo and time signature that change over the song; and export to audio files.

| File | Requirement ids |
|---|---|
| [The Timeline](01-timeline.md) | TLN, TR-15 on, SYNC-14 on, PLG-73 |
| [Grid and Timeline](02-grid-and-timeline.md) | GRID-60 on, REC |
| [Editing](03-editing.md) | TED |
| [Automation](04-automation.md) | AUT, MIX-14, MOD-26 on |
| [Clip Automation and Clip Modulation](05-clip-envelopes.md) | CLA, CLM |
| [Tempo and time signature](06-tempo.md) | TMP |
| [Export](07-export.md) | EXP |
| [Project and performance](08-project-and-performance.md) | PRJ-44 on, PERF-8 on |
| [The window](09-window.md) | UI-120 on |
| [Acceptance](10-acceptance.md) | TEST-13 on, scenarios 29 on |

Beside them: the [open points](open-points.md), a [proposed split into tickets](tickets.md), and the [coverage list](coverage.md).

## Decided before

With the user, on 2026-12-22: tracks are rows in the Timeline, behind a *Grid | Timeline* switch that works in both layouts; and taking over by hand works for automation as it does for a Range ([MOD-24](../look/04-modulation.md)).

## Not in milestone 3

| What | Where it goes |
|---|---|
| Recording audio and MIDI, arming, monitoring, count-in, punching in, takes | Milestone 4 |
| Exporting what a modular or a synthesizer plays; external instruments and effects | Milestone 4 |
| Playing long files from the disk ([Q12](open-points.md#q12)) | Milestone 4 |
| Freezing and bouncing a track with its Devices | Milestone 5 |
| Transforms of notes, reversing them included; grooves | Milestone 5 |
| MIDI mapping, and so moving automation from a controller | Milestone 5 |
| Named places on the Timeline ([Q14](open-points.md#q14)) | Proposed: milestone 5 |
| A clip that leads the tempo for as long as it plays ([Q8](open-points.md#q8)) | Not planned |
| A Modulator with a curve the user draws, which milestone 2 left for now ([modulators](../m2/04-modulators.md), point 4) | Not planned: a Clip Modulation curve with a loop of its own does most of it |

**The seams with milestone 4.** *Record* is one button, and what it records grows ([REC-1](02-grid-and-timeline.md)). Milestone 4 adds arming to the rows, where frame 8 of the design has it, and decides what a loop range does while recording ([REC-8](02-grid-and-timeline.md)). A recorded clip is a Timeline clip like any other. An export in real time joins [EXP-15](07-export.md).

## Where it is hard

- **Jumping with stretched clips** ([TR-15](01-timeline.md)). A clip in High quality must hear a tenth of a second of audio before it sounds. With many of them, a jump at once is not possible without a dropout, so it comes up to half a second later. The loop knows its jump ahead and has no such wait.
- **Tempo ramps and stretching ahead** ([TMP-5](06-tempo.md)). One step of the stretcher is begun before its block, at a tempo it has to foresee.
- **Splitting blocks** ([TMP-3](06-tempo.md), [TR-19](01-timeline.md)). A block is at one tempo, so each step of a ramp and each return of the loop splits it. Each part is a round trip to the Sandboxes. The shortest step, at 999 BPM, is 3.8 ms, more than a block of 128 frames at 48 kHz, so small buffers are split once at most; a block of 4096 frames may be split over twenty times.
- **Plugins across a jump** ([TR-16](01-timeline.md)). They cannot be told what they would have played before it. Their notes end, their parameters get the value of the new place, and what rings in them rings on.
- **The same sound live and exported** ([EXP-13](07-export.md)). It needs the device's own block length, since feedback through Sends depends on it.

## What it changes in the milestones before

To be changed there once this is agreed; nothing has been changed yet.

- [TR-2](../m1/02-transport-and-grid.md): the second Stop goes back to where playing started, a third to tick 0 ([TR-21](01-timeline.md)).
- [TR-13](../m2/01-launching.md): on the Timeline, bars are counted from the time signature changes there and not from what was played ([TMP-8](06-tempo.md)).
- [GRID-46](../m2/01-launching.md) and point 4 of [launching](../m2/01-launching.md): with tempo changes on the Timeline, a Scene's tempo is held and not the Project's ([TMP-11](06-tempo.md)).
- [GRID-3](../m1/02-transport-and-grid.md), [GRID-10](../m1/02-transport-and-grid.md) and [GRID-42](../m2/01-launching.md): to stop a track also means to take it off the Timeline ([GRID-65](02-grid-and-timeline.md)).
- [SYNC-12](../m1/07-cv-and-sync.md): *clips play on* after a Song Position holds for clips of the Grid ([SYNC-15](01-timeline.md)).
- [MOD-1](../m1/09-modulation.md): its remark on automation gives way to the order in [AUT-7](04-automation.md). [MOD-25](../look/04-modulation.md) likewise, to [MOD-26](04-automation.md).
- [GRID-20](../m1/02-transport-and-grid.md): holds beyond milestone 1 ([TLN-11](01-timeline.md)).
- [UI-50](../look/01-window.md): the *Grid | Timeline* switch is shown ([UI-120](09-window.md)).

## Where the documents disagree

| Where | What | Here |
|---|---|---|
| [Outline](../outline.md) and [ADR 0010](../../adr/0010-modulation-offset-and-range.md) against [MOD-24](../look/04-modulation.md) | The outline says a parameter driven by a Range cannot be overridden, the ADR that its control is disabled. The look, agreed later, lets the hand take it over | The look counts. Both texts should change |
| Outline against [roadmap](../roadmap.md) | Recording a Grid performance is in the outline only | [Q5](open-points.md#q5) |
| Outline against roadmap | Real-time export with hardware is in the outline's milestone 3, but audio inputs come in milestone 4 | [Q7](open-points.md#q7) |
| Outline against roadmap | A clip as tempo leader is in the outline only | [Q8](open-points.md#q8) |
| Outline against [glossary](../../../GLOSSARY.md) | The outline has Clip Automation *inside clips*, the glossary inside a *Grid* clip | The glossary counts: lanes do that work on the Timeline ([CLA-5](05-clip-envelopes.md)) |
| Outline | FLAC with 32 bits: few programs read it, and it could not hold float | FLAC has 16 and 24 ([EXP-6](07-export.md)) |
| Glossary | *Take over* names only a Range | See below |
| [PRODUCT.md](../../../PRODUCT.md) | Calls milestone 2 under way | To be updated |

## New terms

Proposed for the [glossary](../../../GLOSSARY.md), which is not changed yet. Until then the files write them in lower case:

- **Automation**: The change of a parameter's Base Value over the time of the Timeline, written as points. *Avoid:* automation envelope.
- **Lane**: The row under a track that holds the Automation of one Destination.
- **Point**: A place in a Lane or in an envelope of a clip, with a time and a value.
- **With the Timeline, with the Grid**: What a track plays from. It is with one or the other.
- **Back to Timeline**: Brings a track that is with the Grid back to its clips on the Timeline. *Avoid:* return (a Return is a track).
- **Record**: To write what is played into the Timeline. In milestone 3, a performance in the Grid and the controls that are moved.
- **Locate**: To move the Transport to a place on the Timeline.
- **Loop range**: The part of the Timeline that plays round and round while its switch is on. *Avoid:* loop alone, which is a clip's.
- **Time selection**: A span of time over one or more rows of the Timeline.
- **Crossfade**: The span in which one audio clip fades out while the next fades in.
- **Consolidate**: To replace several clips of a track by one that sounds the same.
- **Tempo change**, **time signature change**: A place on the Timeline from which another tempo or time signature counts. A **ramp** goes evenly from one tempo change to the next.
- **Export**: To render the Timeline into audio files. *Avoid:* bounce, which is planned for single tracks.

And changed:

- **Take over**: To move by hand a control that a Range, Automation or Clip Automation drives. What drives it waits until the control is released.
- **Release**: Gives a control that was taken over back to what drives it.
- **Clip**, **Clip Modulation**: the envelopes of Clip Modulation are the clip's, the Modulation Source is the track's ([Q3](open-points.md#q3)).

## Checking the coverage

`cmake/check_requirement_coverage.cmake` reads the numbered files and `coverage.md` of a milestone, and passes for this one as it is. To register it as a test, add `m3` to the loop over the milestones in `tests/CMakeLists.txt` and to the usage line in the script, and name it in `AGENTS.md`. The script needs no other change: there are more than the 100 requirements it asks for.

It is checked in one place already: `.github/workflows/documents.yml` runs the script for every `docs/spec/*/coverage.md`, so a pull request with this draft is checked in CI without being registered.
