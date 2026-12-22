# Milestone 2: mixing and devices

Reviewed and agreed on 2026-12-13. It adds to [milestone 1](../m1/README.md), whose rules stay as they are except where a file here says otherwise.

Groups, Returns, Sends, sidechains and free routing to hardware outputs; Stacks with Layers and Macros; envelope, follower and step sequencer beside the LFO, and modulation that differs from note to note; seven built-in effects; launch modes and Next Actions in the Grid.

| File | Requirement ids |
|---|---|
| [Launching and Next Actions](01-launching.md) | GRID-30 on, TR-13, NEXT |
| [Groups, Returns, Sends and routing](02-routing.md) | GRP, SEND, SIDE, MIX-10 on, TRK-20 on, PLG-60 on, SIG-5, LAT-4 on |
| [Stacks, Layers and Macros](03-stacks.md) | STK, MAC |
| [Modulators and per-voice modulation](04-modulators.md) | MOD-17 on, ENV, FOL, SEQ, RND, VOX |
| [Devices, presets and plugin panels](05-devices-and-presets.md) | DEV, PLG-70 on |
| [Built-in effects](06-effects.md) | FX, UTL, EQ, PEQ, CMP, FLT, DLY, RVB |
| [Project, window and performance](07-project-ui-and-performance.md) | PRJ-40 on, UI-30 on, PERF-4 on |
| [Acceptance](08-acceptance.md) | TEST-6 on, scenarios 11 on |

## Decided in review

Each file ends with what was decided about it and why. These matter most, because much code depends on them or they are hard to change later:

1. Sends are pre- or post-fader each, not per Return, and a muted track sends nothing ([routing](02-routing.md), points 1 and 2).
2. Next Actions happen exactly when they are due, with one percentage between two choices ([launching](01-launching.md), points 1 and 2).
3. A Scene's tempo and time signature change the Project's, and a time signature starts a new bar where it changes ([launching](01-launching.md), point 4 and TR-13).
4. Per-voice modulation reaches CLAP plugins and CV voices now; VST3 plugins get it from the most recent note until milestone 5 ([modulators](04-modulators.md), point 2).
5. Two reverbs are built early and a person chooses by ear ([effects](06-effects.md), point 3).

Values marked *(proposed)* throughout were accepted as starting points, and may still change once they can be heard and used.

## Changes to the outline

- Launch velocity moved to milestone 5, where MIDI mapping gives launches a velocity ([launching](01-launching.md), point 5).
- Cue output and the crossfader, which the outline puts after this milestone, got a place: milestone 5 ([routing](02-routing.md), point 5).

## Order of work

A proposal for splitting the milestone into tickets. Each step can be used as soon as it is done.

1. Groups, then Returns and Sends, solo, outputs and inputs, with latency compensation over all of it. Everything later stands on this.
2. The shared parts of built-in effects with the utility, the EQs and the filter; then delay, compressor with sidechains, and the reverb.
3. Envelope and step sequencer, triggers, then the follower.
4. Stacks and Macros, zones and the Layer Selector, presets.
5. Per-voice modulation.
6. Launch modes, Scene tempo, then Next Actions. These depend on nothing above and can be moved up.
7. Acceptance, performance, window tests and the manual.

## Not in milestone 2

The Timeline, automation and export; Clip Automation and Clip Modulation; hardware audio inputs and recording; MIDI mapping, launch velocity, cue output and crossfader; MPE and VST3 per-note controls; MIDI effects; CV input; the other built-in effects; built-in instruments; the browser; freeze and bounce; releases.
