# Milestone 4: recording

Agreed with the user on 2026-12-23, who settled the [open points](open-points.md). One point is open, whether CV gets a tab of its own ([Q17](open-points.md#q17)). Values marked *(proposed)* are starting points and may still change once they can be used.

It adds to [milestone 1](../m1/README.md), [milestone 2](../m2/README.md), [the new look](../look/README.md) and [milestone 3](../m3/README.md), whose rules stay as they are except where a file here says otherwise.

Sound and notes from outside, recorded into the Timeline and into Slots; takes, and choosing from them; long files played from the disk; transients, tempo detection and a Stretch mode for drums; gear outside the computer used like a Device and in time with the mix; a tuner that puts a modular's oscillators in tune; and the small tools of a modular as Modulators.

| File | Requirement ids |
|---|---|
| [Inputs, monitoring and latency](01-inputs-and-monitoring.md) | IO-7 on, TRK-31 on, LAT-6 on, SYNC-16, MID-41 on, CV-34 |
| [Recording](02-recording.md) | REC-10 on, GRID-72 on, MID-43 on |
| [Takes](03-takes.md) | TAKE |
| [Playing from the disk](04-from-the-disk.md) | DSK, TLN-13 |
| [Transients, tempo and Slices](05-transients-and-stretch.md) | AUD-51 on |
| [Hardware Instruments and Hardware Effects](06-hardware-devices.md) | HWD, EXP-17 on |
| [The oscillator tuner](07-tuner.md) | TUN, CV-35 |
| [CV](11-cv-tools.md) | TOOL, CV-36 on, SYNC-17 on, PERF-20 |
| [Project and performance](08-project-and-performance.md) | PRJ-48 on, PERF-14 on |
| [The window](09-window.md) | UI-140 on |
| [Acceptance](10-acceptance.md) | TEST-18 on, scenarios 44 on |

Beside them: the [open points](open-points.md), a [split into tickets](tickets.md), the [coverage list](coverage.md), the [listening checks](listening.md), and three decisions: [takes](../../adr/0020-takes-in-rows-beside-the-clips.md), [recorded files](../../adr/0021-recordings-written-in-place.md) and [the mix waiting for hardware](../../adr/0022-the-mix-waits-for-hardware.md).

## What is there already

- *Record*, which writes launches and moved controls into the Timeline, as one undo step, and into the recovery copy while it goes on.
- Named hardware inputs, mono and in pairs, in the settings and as JACK ports. Their sound reaches the engine, and nothing reads it.
- Notes that come in are placed on the frame they arrived on and play an Instrument. Other messages are dropped. `Engine::set_pitch_bend()` bends the pitch and gate device, and nothing calls it.
- The output's latency, as JACK reports it. The input's is not asked for.
- An export that writes WAV with RF64, a WAV reader, and Anchors that make a rendered clip play its file directly.

## Not in milestone 4

| What | Where it goes |
|---|---|
| MIDI mapping, and so starting a recording from a pedal ([Q15](open-points.md#q15)) | Milestone 5 |
| Recording voltages; the new CV modules with a copy for each voice | Milestone 5 |
| Quantizing and humanizing notes; grooves | Milestone 5 |
| Pressure on single keys, MPE, scales and tunings other than equal temperament | Milestone 5 |
| Freezing and bouncing a track with its Devices | Milestone 5 |
| Takes in Slots; recording sound over sound in a Slot | Not planned |
| Recording files with more than two channels | Not planned |

## Where it is hard

- **A clip that plays before the document has it** ([GRID-74](02-recording.md)). The loop has to follow on the sample on which the recording ends, but the UI thread makes the clip, and the last of its sound is still on its way in.
- **Never losing anything, and never waiting** ([REC-29](02-recording.md) to [REC-34](02-recording.md)). The audio thread may not allocate, and a disk can stand still for seconds. So the memory for it is made ready before.
- **Latency that is reported wrongly** ([LAT-6](01-inputs-and-monitoring.md)). Many USB interfaces leave out their converters, and PipeWire can change the buffer size at any time. Placing by what is reported is right to a few milliseconds; to the sample only once it is measured.
- **Live and compensated on one track** ([LAT-8](01-inputs-and-monitoring.md)). The delay that lines tracks up has to go ahead of the chain where something is played live, and all that is worked out from it, modulation included, with it.
- **The disk, and everything that jumps** ([DSK-3](04-from-the-disk.md)). Launches, nudges, Legato, locates and loops of stretched and reversed clips all need sound from a place that was not known a moment ago.
- **What is heard as a hit** ([AUD-52](05-transients-and-stretch.md)). It can be measured against known drums and still be wrong on others, so every transient can be corrected by hand.

## What it changes in the milestones before

Each says so where it stands.

- [REC-8](../m3/02-grid-and-timeline.md): the loop range works while recording if a track is armed ([REC-22](02-recording.md)). Milestone 3 left this open for here.
- [REC-6](../m3/02-grid-and-timeline.md): a crash loses at most 5 s, not up to the autosave interval ([REC-34](02-recording.md)).
- [REC-1](../m3/02-grid-and-timeline.md) and [UI-132](../m3/09-window.md): *Record* takes inputs too; with Lock on, an empty Slot of an armed track can still be recorded into ([UI-154](09-window.md)).
- [EXP-15](../m3/07-export.md), [EXP-12](../m3/07-export.md), [EXP-13](../m3/07-export.md): an export with hardware can run in real time, is heard, sends notes and voltages, and is then not the same twice ([EXP-17](06-hardware-devices.md) to [EXP-21](06-hardware-devices.md)).
- [TLN-11](../m3/01-timeline.md) and [GRID-20](../m1/02-transport-and-grid.md): long files play from the disk ([DSK-1](04-from-the-disk.md)).
- [TRK-11](../m1/05-tracks-and-mixer.md): *Auto* counts armed tracks too ([TRK-35](01-inputs-and-monitoring.md)). [TRK-25](../m2/02-routing.md): the monitor has three states ([TRK-34](01-inputs-and-monitoring.md)).
- [LAT-1 and LAT-2](../m1/01-engine-and-audio-io.md): what is played live is not held back ([LAT-8](01-inputs-and-monitoring.md)).
- [CV-6](../m1/07-cv-and-sync.md): what goes to an Outboard leaves early ([LAT-10](01-inputs-and-monitoring.md)).
- [CV-12](../m1/07-cv-and-sync.md): is connected to a pitch wheel ([CV-34](01-inputs-and-monitoring.md)). [MID-2](../m1/04-midi-clips.md) and [MID-40](../m1/04-midi-clips.md): controllers are imported and passed on too.
- [AUD-20](../m1/03-audio-clips.md): the source tempo can come from the transients ([AUD-54](05-transients-and-stretch.md)). [AUD-30](../m1/03-audio-clips.md): the modes have their final names ([AUD-67](05-transients-and-stretch.md)).
- [PRJ-20](../m1/08-project.md), as decided on 2026-12-13: a Project that was never saved has a recovery copy from its first recording on ([REC-28](02-recording.md)).
- [MOD-13](../m1/09-modulation.md): most modulation is worked out every 16 frames, with lines between ([TOOL-38](11-cv-tools.md)). [MOD-21](../m2/04-modulators.md): a trigger is a gate that is patched in ([TOOL-47](11-cv-tools.md)). [MOD-20](../m2/04-modulators.md), [VOX-2](../m2/04-modulators.md) and [CV-17](../m1/07-cv-and-sync.md): what goes from 0 or −1 to +1 there is in volts ([TOOL-43](11-cv-tools.md)). [CV-1](../m1/07-cv-and-sync.md): a CV output is called *Hardware CV out* ([TOOL-46](11-cv-tools.md)).

## Where the documents disagree

| Where | What | Here |
|---|---|---|
| [Outline](../outline.md) against [roadmap](../roadmap.md) | Punching, compensation, playing from the disk, quantizing audio and export in real time are in the outline only | All are in, since milestone 3 counts on them or recording needs them |
| [Glossary](../../../GLOSSARY.md) against the roadmap | The glossary calls a CV input a Modulation Source; the roadmap had it in milestone 5 | [CV-37](11-cv-tools.md) |
| [Cleanroom](../../adr/0002-cleanroom-from-own-spec.md) against roadmap and outline | "External instrument" and "external effect" are close to names that other programs use for such Devices | *Hardware Instrument* and *Hardware Effect*, after our own *hardware output* |
| [LAT-1](../m1/01-engine-and-audio-io.md) against playing live | Everything arrives together, so a latent plugin anywhere makes every keyboard late | [LAT-8](01-inputs-and-monitoring.md) |

## New terms

They are in the [glossary](../../../GLOSSARY.md), as proposals like the rest: *Arm*, *Monitor*, *Round trip*, *Outboard*, *Count-in*, *Punch*, *Take*, *Use*, *Keep what was played*, *Controller curve*, *Transient*, *Slice*, *Hardware Instrument*, *Hardware Effect*, *Pitch table*. *Record* gets a wider meaning. *Tape*, *Smooth* and *Slices* are the names of the Stretch modes, and *CV*, *CV module*, *Gate*, *Notes cable*, *Hardware CV out* and *Hardware CV in* belong to CV.
